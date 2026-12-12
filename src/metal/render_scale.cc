// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "render_scale.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string_view>
#include <string>
#include <vector>

#include "bindings.h"
#include "ao_scale.h"
#include "cloud_scale.h"
#include "bloom_scale.h"
#include "nightcap/air/metallib.h"
#include "nightcap/metal/pipeline.h"
#include "nightcap/metal/shader.h"
#include "nightcap/metal/upscale.h"

namespace nightcap::metal {
namespace {

constexpr std::uint32_t kHalvings = 5;

std::atomic<int> g_percent{100};
// Width in the high half, height in the low.
std::atomic<std::uint64_t> g_screen{0};
std::atomic<bool> g_told_readable{false};
std::atomic<int> g_told_written{0};

constexpr std::string_view kCloudShaders[] = {"CloudsDistFS", "CloudsDist2dFS", "CloudsWindFS", "CloudsWind2dFS"};
constexpr std::string_view kCloudParamsType = "CB4";
std::vector<std::uint64_t> g_cloud_fingerprints;
std::mutex g_cloud_lock;

constexpr std::string_view kAoShaders[] = {"AoBlurUpsampleCS"};
constexpr std::string_view kAoDepthShaders[] = {"HBAODepthDownFS"};
std::vector<std::uint64_t> g_ao_depth_fingerprints;
constexpr std::string_view kAoParamsType = "CB1";
std::vector<std::uint64_t> g_ao_fingerprints;
std::mutex g_ao_lock;
// Once per constant: a value that is neither k / asked nor k / made means k was read wrong.
void TellUnfitted(const Fit (&fits)[2], const std::byte* at, const char* what, float k, VkExtent2D asked) {
    if (fits[0] != Fit::kUnknown && fits[1] != Fit::kUnknown) return;
    static std::mutex lock;
    static std::vector<std::string> told;
    const std::lock_guard guard(lock);
    if (std::ranges::find(told, what) != told.end()) return;
    told.emplace_back(what);
    float now[2];
    std::memcpy(now, at, sizeof now);
    std::fprintf(stderr, "[upscale] %s is (%g, %g), not %g / %ux%u: left as is\n", what, now[0], now[1], k, asked.width,
                 asked.height);
}

bool Divides(std::uint32_t part, std::uint32_t whole, std::uint32_t halvings) {
    const std::uint32_t step = 1U << halvings;
    return part == whole >> halvings || part == (whole + step - 1) >> halvings;
}

// One or two channels: never a scene's colour, which holds red, green, blue and alpha.
bool FewChannels(std::uint64_t mtl_pixel_format) {
    const std::optional<PixelFormat> format = FindPixelFormat(mtl_pixel_format);
    if (!format || format->aspects != VK_IMAGE_ASPECT_COLOR_BIT) return false;
    const auto in = [f = format->format](VkFormat first, VkFormat last) { return f >= first && f <= last; };
    return in(VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_SRGB) || in(VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_SFLOAT) ||
           in(VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_SFLOAT);
}

std::uint32_t Scale(std::uint32_t value, int percent) {
    return std::max<std::uint32_t>(
        1, static_cast<std::uint32_t>((static_cast<std::uint64_t>(value) * static_cast<std::uint64_t>(percent) + 50) /
                                      100));
}

}

ScaledTarget FitTarget(const TextureDescriptor& d, VkExtent2D screen, int percent) {
    if (percent <= 0 || percent >= 100 || screen.width == 0 || screen.height == 0) return {};
    if (d.type != TextureType::k2D && d.type != TextureType::k2DMultisample) return {};
    if ((d.usage & kTextureUsageRenderTarget) == 0 || d.mip_levels != 1 || d.array_length != 1) return {};
    bool fits = false;
    for (std::uint32_t halvings = 0; halvings <= kHalvings && !fits; ++halvings) {
        fits = Divides(d.width, screen.width, halvings) && Divides(d.height, screen.height, halvings);
    }
    if (!fits) return {};
    if ((d.usage & kTextureUsageShaderWrite) != 0 && FewChannels(d.pixel_format)) return {TargetFit::kWritten, {}};
    if (d.storage != StorageMode::kPrivate && d.storage != StorageMode::kMemoryless) return {TargetFit::kReadable, {}};
    return {TargetFit::kScaled, {Scale(d.width, percent), Scale(d.height, percent)}};
}

std::optional<VkExtent2D> ScaledTargetSize(const TextureDescriptor& descriptor) {
    const std::uint64_t screen = g_screen.load(std::memory_order_relaxed);
    const ScaledTarget fit =
        FitTarget(descriptor, {static_cast<std::uint32_t>(screen >> 32), static_cast<std::uint32_t>(screen)},
                  g_percent.load(std::memory_order_relaxed));
    if (fit.fit == TargetFit::kReadable && !g_told_readable.exchange(true)) {
        std::fprintf(stderr, "[upscale] a %ux%u render target the CPU can read (storage %llu) stays at full size\n",
                     descriptor.width, descriptor.height, static_cast<unsigned long long>(descriptor.storage));
    }
    if (fit.fit == TargetFit::kWritten && g_told_written.fetch_add(1, std::memory_order_relaxed) < 4) {
        std::fprintf(stderr, "[upscale] a %ux%u render target shaders write (usage %llu) stays at full size\n",
                     descriptor.width, descriptor.height, static_cast<unsigned long long>(descriptor.usage));
    }
    if (fit.fit != TargetFit::kScaled) return std::nullopt;
    return fit.size;
}

TextureRegion MadeRegion(const Texture& texture, TextureRegion region) {
    if (!texture.scaled()) return region;
    const VkExtent3D level = texture.LevelExtent(region.level);
    const auto axis = [](std::int32_t& origin, std::uint32_t& size, std::uint32_t asked, std::uint32_t made,
                         std::uint32_t limit) {
        const std::uint64_t start = static_cast<std::uint64_t>(std::max(origin, 0)) * made / asked;
        const std::uint64_t end = ((static_cast<std::uint64_t>(std::max(origin, 0)) + size) * made + asked - 1) / asked;
        origin = static_cast<std::int32_t>(std::min<std::uint64_t>(start, limit));
        size = static_cast<std::uint32_t>(std::min<std::uint64_t>(end, limit) - static_cast<std::uint64_t>(origin));
    };
    const std::uint32_t shift = region.level;
    axis(region.origin.x, region.size.width, std::max(texture.asked().width >> shift, 1U), level.width, level.width);
    axis(region.origin.y, region.size.height, std::max(texture.asked().height >> shift, 1U), level.height,
         level.height);
    return region;
}

void NoteScreenSize(std::uint32_t width, std::uint32_t height) {
    g_screen.store((static_cast<std::uint64_t>(width) << 32) | height, std::memory_order_relaxed);
}

void LoadScaledShaders(const std::filesystem::path& pack) {
    std::ifstream file(pack, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    const std::span<const std::byte> data(reinterpret_cast<const std::byte*>(bytes.data()), bytes.size());
    const auto load = [&](std::span<const std::string_view> names, air::Stage stage, const char* what) {
        const Result<std::vector<PackShader>> shaders = ReadShaderPack(data, names);
        std::vector<std::uint64_t> fingerprints;
        if (shaders) {
            for (const PackShader& shader : *shaders) {
                const Result<std::vector<air::LibraryFunction>> functions = air::ReadMetallib(shader.metallib);
                if (!functions) continue;
                for (const air::LibraryFunction& function : *functions) {
                    if (function.stage == stage) fingerprints.push_back(BitcodeFingerprint(function.bitcode));
                }
            }
        }
        if (fingerprints.empty()) {
            std::fprintf(stderr,
                         "[upscale] %s has none of the %s shaders Nightcap knows; %s may draw wrong below 100%%\n",
                         pack.c_str(), what, what);
        }
        std::ranges::sort(fingerprints);
        const auto [first, last] = std::ranges::unique(fingerprints);
        fingerprints.erase(first, last);
        return fingerprints;
    };
    g_cloud_fingerprints = load(kCloudShaders, air::Stage::kFragment, "cloud");
    g_ao_fingerprints = load(kAoShaders, air::Stage::kKernel, "AO");
    g_ao_depth_fingerprints = load(kAoDepthShaders, air::Stage::kFragment, "HBAO depth");
}

std::optional<std::uint32_t> CloudSizeSlot(const Function& fragment, const air::EntryPoint& entry) {
    if (g_cloud_fingerprints.empty() || !std::ranges::binary_search(g_cloud_fingerprints, fragment.Fingerprint())) {
        return std::nullopt;
    }
    for (const air::Argument& argument : entry.arguments) {
        if (argument.kind == air::Argument::Kind::kBuffer && argument.type_name == kCloudParamsType &&
            argument.buffer_size >= 2 * sizeof(float) && argument.index < kBufferSlots) {
            return argument.index;
        }
    }
    return std::nullopt;
}

void ScaleCloudSize(const StageBindings& fragment, std::uint32_t slot, VkExtent2D asked, VkExtent2D made) {
    if ((asked.width == made.width && asked.height == made.height) || made.width == 0 || made.height == 0) return;
    const StageBindings::BufferBinding& bound = fragment.buffers[slot];
    if (bound.buffer == nullptr || bound.offset + 2 * sizeof(float) > bound.buffer->length()) return;
    auto* const contents = static_cast<std::byte*>(bound.buffer->contents());
    if (contents == nullptr) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true)) {
            std::fputs("[upscale] the clouds' constants are in GPU-only memory; clouds may draw wrong below 100%\n",
                       stderr);
        }
        return;
    }
    std::byte* const size = contents + bound.offset;
    const std::lock_guard guard(g_cloud_lock);
    const Fit fits[2] = {
        FitInverseSize(size, 2.0F, asked.width, made.width),
        FitInverseSize(size + sizeof(float), 2.0F, asked.height, made.height)};
    TellUnfitted(fits, size, "the clouds' size", 2.0F, asked);
    if (fits[0] == Fit::kFitted || fits[1] == Fit::kFitted) bound.buffer->Modified(bound.offset, 2 * sizeof(float));
}

std::optional<AoSlots> AoUpsampleSlots(const Function& kernel, const air::EntryPoint& entry) {
    if (g_ao_fingerprints.empty() || !std::ranges::binary_search(g_ao_fingerprints, kernel.Fingerprint())) {
        return std::nullopt;
    }
    std::optional<std::uint32_t> constants;
    std::optional<std::uint32_t> output;
    for (const air::Argument& argument : entry.arguments) {
        if (argument.kind == air::Argument::Kind::kBuffer && argument.type_name == kAoParamsType &&
            argument.buffer_size >= kSsaoParamsAt + 4 * sizeof(float) && argument.index < kBufferSlots) {
            constants = argument.index;
        }
        if (argument.kind == air::Argument::Kind::kTexture && air::IsStorage(argument.access) &&
            argument.index < kTextureSlots) {
            output = argument.index;
        }
    }
    if (!constants || !output) return std::nullopt;
    return AoSlots{*constants, *output};
}

void ScaleAoSize(const StageBindings& kernel, std::uint32_t slot, VkExtent2D asked, VkExtent2D made) {
    if ((asked.width == made.width && asked.height == made.height) || made.width == 0 || made.height == 0) return;
    const StageBindings::BufferBinding& bound = kernel.buffers[slot];
    constexpr std::size_t kBytes = 4 * sizeof(float);
    if (bound.buffer == nullptr || bound.offset + kSsaoParamsAt + kBytes > bound.buffer->length()) return;
    auto* const contents = static_cast<std::byte*>(bound.buffer->contents());
    if (contents == nullptr) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true)) {
            std::fputs("[upscale] the AO constants are in GPU-only memory; AO may draw wrong below 100%\n", stderr);
        }
        return;
    }
    std::byte* const params = contents + bound.offset + kSsaoParamsAt;
    const std::lock_guard guard(g_ao_lock);
    bool fitted = false;
    for (std::size_t pair = 0; pair < 2; ++pair) {
        std::byte* const at = params + pair * 2 * sizeof(float);
        const Fit fits[2] = {
            FitInverseSize(at, 1.0F, asked.width, made.width),
            FitInverseSize(at + sizeof(float), 1.0F, asked.height, made.height)};
        TellUnfitted(fits, at, "the AO upsampler's SSAOParams", 1.0F, asked);
        fitted = fitted || fits[0] == Fit::kFitted || fits[1] == Fit::kFitted;
    }
    if (fitted) bound.buffer->Modified(bound.offset + kSsaoParamsAt, kBytes);
}

std::optional<AoSlots> AoDepthDownSlots(const Function& fragment, const air::EntryPoint& entry) {
    if (g_ao_depth_fingerprints.empty() ||
        !std::ranges::binary_search(g_ao_depth_fingerprints, fragment.Fingerprint())) {
        return std::nullopt;
    }
    std::optional<std::uint32_t> constants;
    std::optional<std::uint32_t> depth;
    for (const air::Argument& argument : entry.arguments) {
        if (argument.kind == air::Argument::Kind::kBuffer && argument.type_name == kAoParamsType &&
            argument.buffer_size >= 4 * sizeof(float) && argument.index < kBufferSlots) {
            constants = argument.index;
        }
        if (argument.kind == air::Argument::Kind::kTexture && argument.index < kTextureSlots) depth = argument.index;
    }
    if (!constants || !depth) return std::nullopt;
    return AoSlots{*constants, *depth};
}

void ScaleAoDepthSize(const StageBindings& fragment, std::uint32_t slot, VkExtent2D asked, VkExtent2D made) {
    if ((asked.width == made.width && asked.height == made.height) || made.width == 0 || made.height == 0) return;
    const StageBindings::BufferBinding& bound = fragment.buffers[slot];
    constexpr std::size_t kBytes = 4 * sizeof(float);
    if (bound.buffer == nullptr || bound.offset + kBytes > bound.buffer->length()) return;
    auto* const contents = static_cast<std::byte*>(bound.buffer->contents());
    if (contents == nullptr) return;
    std::byte* const at = contents + bound.offset;
    float size[4];
    std::memcpy(size, at, sizeof size);
    const auto near = [](float value, std::uint32_t side) { return std::abs(value - static_cast<float>(side)) < 0.5F; };
    if (near(size[0], made.width) && near(size[1], made.height)) return;
    if (!near(size[0], asked.width) || !near(size[1], asked.height)) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true)) {
            std::fprintf(stderr, "[upscale] HBAO's TextureSize is %gx%g (%g, %g), not the depth's %ux%u: left as is\n",
                         size[0], size[1], size[2], size[3], asked.width, asked.height);
        }
        return;
    }
    const float fitted[4] = {
        static_cast<float>(made.width), static_cast<float>(made.height), 1.0F / static_cast<float>(made.width),
        1.0F / static_cast<float>(made.height)};
    std::memcpy(at, fitted, sizeof fitted);
    bound.buffer->Modified(bound.offset, kBytes);
}

std::array<std::uint32_t, 3> ScaledGroups(const std::array<std::uint32_t, 3>& groups,
                                          const std::array<std::uint32_t, 3>& threads_per_group, VkExtent2D asked,
                                          VkExtent2D made) {
    const auto fit = [](std::uint32_t count, std::uint32_t size, std::uint32_t asked_side, std::uint32_t made_side) {
        if (size == 0 || asked_side == 0 || made_side >= asked_side) return count;
        const std::uint64_t threads = static_cast<std::uint64_t>(count) * size * made_side / asked_side;
        return std::max<std::uint32_t>(1, static_cast<std::uint32_t>((threads + size - 1) / size));
    };
    return {
        fit(groups[0], threads_per_group[0], asked.width, made.width),
        fit(groups[1], threads_per_group[1], asked.height, made.height), groups[2]};
}

void SetSceneRenderScale(int percent) { g_percent.store(std::clamp(percent, 1, 100), std::memory_order_relaxed); }

}
