// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bloom_scale.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "bindings.h"
#include "nightcap/air/metallib.h"
#include "nightcap/metal/bloom.h"
#include "nightcap/metal/pipeline.h"
#include "nightcap/metal/shader.h"

namespace nightcap::metal {
namespace {

// The tables between the names and the variant entries are skipped: the
// entries end where the first one's metallib starts.
constexpr char kPackMagic[] = {'R', 'B', 'X', 'S'};
constexpr std::size_t kShaderCountAt = 12, kVariantCountAt = 14, kNamesAt = 0x54, kNameStride = 68, kNameLength = 64;
constexpr std::size_t kEntrySize = 64, kEntryOffsetAt = 16, kEntrySizeAt = 20, kEntryShaderAt = 30;
constexpr std::size_t kTableReach = 0x10000;
// A variant's metallib follows a short header of its own.
constexpr std::size_t kMetallibReach = 32, kMetallibSizeAt = 0x10;

// They pick the scene's bright parts out for bloom. Their Params (CB1)
// holds BloomEffect's intensity at [11].x and its threshold at [11].y.
constexpr std::string_view kBloomShaders[] = {
    "DownSampleGjoelFS", "DownSampleGjoelLinearFS", "DownSampleGlowTemporal8x8FS", "DownSampleGlowTemporalLinear8x8FS"};
constexpr std::string_view kParamsType = "CB1";
constexpr std::uint64_t kIntensityAt = 11 * 16, kThresholdAt = kIntensityAt + 4;

std::atomic<float> g_strength{1.0F};
std::atomic<float> g_threshold{0.0F};
std::mutex g_lock;
std::vector<std::uint64_t> g_fingerprints;
BloomMemo g_memo;

template <class T>
T ReadAt(std::span<const std::byte> data, std::size_t at) {
    T value{};
    if (at <= data.size() && sizeof(T) <= data.size() - at) std::memcpy(&value, data.data() + at, sizeof(T));
    return value;
}

std::string_view NameAt(std::span<const std::byte> pack, std::size_t at) {
    const auto* text = reinterpret_cast<const char*>(pack.data() + at);
    return {text, strnlen(text, kNameLength)};
}

// The file stays mapped: the fingerprints are taken once, at start.
std::span<const std::byte> MapFile(const std::filesystem::path& path) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    struct stat info{};
    void* data = MAP_FAILED;
    if (fstat(fd, &info) == 0 && info.st_size > 0) {
        data = mmap(nullptr, static_cast<std::size_t>(info.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    }
    close(fd);
    if (data == MAP_FAILED) return {};
    return {static_cast<const std::byte*>(data), static_cast<std::size_t>(info.st_size)};
}

}

Result<std::vector<PackShader>> ReadShaderPack(std::span<const std::byte> pack,
                                               std::span<const std::string_view> names) {
    if (pack.size() < kNamesAt || std::memcmp(pack.data(), kPackMagic, sizeof kPackMagic) != 0) {
        return fail("not a shader pack");
    }
    const std::size_t shaders = ReadAt<std::uint16_t>(pack, kShaderCountAt);
    const std::size_t variants = ReadAt<std::uint16_t>(pack, kVariantCountAt);
    const std::size_t names_end = kNamesAt + shaders * kNameStride;
    if (names_end > pack.size()) return fail("the shader pack's names run past its end");
    std::vector<std::string_view> wanted(shaders);
    for (std::size_t i = 0; i < shaders; ++i) {
        const std::string_view name = NameAt(pack, kNamesAt + i * kNameStride);
        if (std::ranges::find(names, name) != names.end()) wanted[i] = name;
    }
    std::optional<std::size_t> table;
    for (std::size_t at = names_end; at < names_end + kTableReach && at + kEntrySize <= pack.size(); ++at) {
        if (ReadAt<std::uint32_t>(pack, at + kEntryOffsetAt) == at + variants * kEntrySize) {
            table = at;
            break;
        }
    }
    if (!table) return fail("the shader pack has no variant table where it was looked for");
    std::vector<PackShader> out;
    for (std::size_t i = 0; i < variants; ++i) {
        const std::size_t entry = *table + i * kEntrySize;
        const std::size_t shader = ReadAt<std::uint16_t>(pack, entry + kEntryShaderAt);
        if (shader >= shaders || wanted[shader].empty()) continue;
        const std::size_t offset = ReadAt<std::uint32_t>(pack, entry + kEntryOffsetAt);
        const std::size_t size = ReadAt<std::uint32_t>(pack, entry + kEntrySizeAt);
        if (offset > pack.size() || size > pack.size() - offset) return fail("a shader pack variant runs past its end");
        const std::span<const std::byte> blob = pack.subspan(offset, size);
        std::size_t start = 0;
        while (start + 4 <= std::min(blob.size(), kMetallibReach) && std::memcmp(blob.data() + start, "MTLB", 4) != 0) {
            ++start;
        }
        const auto length = ReadAt<std::uint64_t>(blob, start + kMetallibSizeAt);
        if (start + 4 > std::min(blob.size(), kMetallibReach) || length > blob.size() - start) {
            return fail("a shader pack variant of " + std::string(wanted[shader]) + " holds no metallib");
        }
        out.push_back({wanted[shader], blob.subspan(start, length)});
    }
    return out;
}

float ScaleOnce(BloomMemo& memo, std::byte* at, float strength) {
    float now = 0.0F;
    std::memcpy(&now, at, sizeof now);
    BloomMemo::Written* slot = nullptr;
    for (BloomMemo::Written& written : memo.written) {
        if (written.at == at) slot = &written;
    }
    if (slot != nullptr && slot->value == now) return now;
    // Past the memo's places, a value it wrote itself is still not scaled again.
    for (const BloomMemo::Written& written : memo.written) {
        if (written.at != nullptr && written.value == now) return now;
    }
    if (slot == nullptr) {
        slot = &memo.written[memo.next];
        memo.next = (memo.next + 1) % memo.written.size();
    }
    const float scaled = now * strength;
    std::memcpy(at, &scaled, sizeof scaled);
    *slot = {at, scaled};
    return scaled;
}

Fit FitInverseSize(std::byte* at, float k, std::uint32_t asked, std::uint32_t made) {
    float now = 0.0F;
    std::memcpy(&now, at, sizeof now);
    const auto near = [k](float value) { return std::abs(value - k) <= k * 1e-3F; };
    if (near(now * static_cast<float>(made))) return Fit::kAlready;
    if (!near(now * static_cast<float>(asked))) return Fit::kUnknown;
    const float fitted = k / static_cast<float>(made);
    std::memcpy(at, &fitted, sizeof fitted);
    return Fit::kFitted;
}

float RaiseThreshold(std::byte* at, float floor) {
    float now = 0.0F;
    std::memcpy(&now, at, sizeof now);
    if (!(now >= floor)) std::memcpy(at, &floor, sizeof floor);
    return std::max(now, floor);
}

std::optional<std::uint32_t> BloomParamsSlot(const Function& fragment, const air::EntryPoint& entry) {
    if (g_fingerprints.empty()) return std::nullopt;
    if (!std::ranges::binary_search(g_fingerprints, fragment.Fingerprint())) return std::nullopt;
    for (const air::Argument& argument : entry.arguments) {
        if (argument.kind == air::Argument::Kind::kBuffer && argument.type_name == kParamsType &&
            argument.buffer_size >= kThresholdAt + sizeof(float) && argument.index < kBufferSlots) {
            return argument.index;
        }
    }
    return std::nullopt;
}

void ScaleBloom(const StageBindings& fragment, std::uint32_t slot) {
    const StageBindings::BufferBinding& bound = fragment.buffers[slot];
    if (bound.buffer == nullptr || bound.offset + kThresholdAt + sizeof(float) > bound.buffer->length()) return;
    auto* const contents = static_cast<std::byte*>(bound.buffer->contents());
    if (contents == nullptr) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true)) {
            std::fputs("[bloom] Roblox keeps its bloom settings in GPU-only memory; bloom stays as the game sets it\n",
                       stderr);
        }
        return;
    }
    std::byte* const params = contents + bound.offset;
    const std::lock_guard guard(g_lock);
    float intensity = 0.0F, threshold = 0.0F;
    std::memcpy(&intensity, params + kIntensityAt, sizeof intensity);
    std::memcpy(&threshold, params + kThresholdAt, sizeof threshold);
    const float strength = g_strength.load(std::memory_order_relaxed);
    const float floor = g_threshold.load(std::memory_order_relaxed);
    const float drawn = strength < 1.0F ? ScaleOnce(g_memo, params + kIntensityAt, strength) : intensity;
    const float above = floor > 0.0F ? RaiseThreshold(params + kThresholdAt, floor) : threshold;
    if (drawn != intensity || above != threshold) {
        bound.buffer->Modified(bound.offset + kIntensityAt, 2 * sizeof(float));
    }
    static std::atomic<bool> told{false};
    if ((drawn != intensity || above != threshold) && !told.exchange(true)) {
        std::fprintf(stderr, "[bloom] the game's bloom intensity %.3f and threshold %.3f are drawn as %.3f and %.3f\n",
                     intensity, threshold, drawn, above);
    }
}

void SetBloom(int percent, int threshold_percent, const std::filesystem::path& pack) {
    if (percent >= 100 && threshold_percent <= 0) return;
    const std::span<const std::byte> data = MapFile(pack);
    if (data.empty()) {
        std::fprintf(stderr, "[bloom] could not read %s; bloom stays as the game sets it\n", pack.c_str());
        return;
    }
    const Result<std::vector<PackShader>> shaders = ReadShaderPack(data, kBloomShaders);
    if (!shaders) {
        std::fprintf(stderr, "[bloom] %s: %s; bloom stays as the game sets it\n", pack.c_str(),
                     shaders.error().message.c_str());
        return;
    }
    std::vector<std::uint64_t> fingerprints;
    for (const PackShader& shader : *shaders) {
        const Result<std::vector<air::LibraryFunction>> functions = air::ReadMetallib(shader.metallib);
        if (!functions) continue;
        for (const air::LibraryFunction& function : *functions) {
            if (function.stage == air::Stage::kFragment) fingerprints.push_back(BitcodeFingerprint(function.bitcode));
        }
    }
    if (fingerprints.empty()) {
        std::fputs(
            "[bloom] this client's shader pack has none of the bloom shaders Nightcap knows; bloom stays as the "
            "game sets it\n",
            stderr);
        return;
    }
    std::ranges::sort(fingerprints);
    const auto [first, last] = std::ranges::unique(fingerprints);
    fingerprints.erase(first, last);
    g_fingerprints = std::move(fingerprints);
    percent = std::clamp(percent, 0, 100);
    threshold_percent = std::max(threshold_percent, 0);
    g_strength.store(static_cast<float>(percent) / 100.0F, std::memory_order_relaxed);
    g_threshold.store(static_cast<float>(threshold_percent) / 100.0F, std::memory_order_relaxed);
    const std::string from = threshold_percent > 0 ? "from " + std::to_string(threshold_percent) + "% of white up"
                                                   : "at the game's threshold";
    std::fprintf(stderr, "[bloom] bloom at %d%% of what each game sets, %s, in %zu shader variants\n", percent,
                 from.c_str(), g_fingerprints.size());
}

}
