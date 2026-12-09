// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Runs SGSR 2, FSR 3.1 and TAA on a fixed synthetic frame and prints the GPU
// time of each step (the same work as in game, without the client), or with
// --quality scores their image against an analytic scene.

#include <SDL3/SDL.h>
#include <vk_mem_alloc.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/upscale/camera.h"
#include "nightcap/upscale/frame_gen.h"
#include "nightcap/upscale/upscaler.h"
#include "scene.h"

namespace nightcap::upscale {
namespace {

constexpr std::pair<std::string_view, UpscalerKind> kKinds[] = {
    {"sgsr2", UpscalerKind::kSgsr2}, {"fsr3", UpscalerKind::kFsr3}, {"taa", UpscalerKind::kTaa}};

// TAA only runs with the scene at the display's size.
bool Runs(UpscalerKind kind, int scale) { return kind != UpscalerKind::kTaa || scale == 100; }

struct Options {
    std::vector<UpscalerKind> kinds{UpscalerKind::kSgsr2, UpscalerKind::kFsr3, UpscalerKind::kTaa};
    std::vector<int> scales{50, 67, 80};
    VkExtent2D display{3440, 1360};
    int frames = 300;
    int warmup = 30;
    float sharpness = 0.8F;
    // --quality scores the unsharpened image unless --sharpness is given.
    bool sharpness_given = false;
    bool still = false;
    bool opaque = true;
    // Image quality against an analytic scene instead of GPU time.
    bool quality = false;
    // Generated frames against the analytic scene, without an upscaler.
    bool framegen_quality = false;
    // Frame generation after each upscaled frame: "fsr" on FSR 3.1's dilated
    // scene, "own" dilating it itself, "camera" from the scene's depth and
    // the camera alone, as with no upscaler; empty runs none.
    std::string framegen;
    // FSR 3.1's scatter for the game's motion instead of the gather.
    bool scatter_motion = false;
    // Camera depth and motion at half the render size.
    bool half_size_motion = false;
    // Optical flow at 16-pixel blocks.
    bool coarse_flow = false;
    // The last generated frame's RGBA16F pixels, raw, to compare runs.
    std::string dump_generated;
    std::string json;
};

struct Quality {
    double still_psnr = 0;
    // Mean per-pixel standard deviation of luma over still frames, 0-255.
    double flicker = 0;
    double moving_psnr = 0;
    // Panning eight times as fast: several pixels a frame up close.
    double fast_psnr = 0;
    // Mean |frame-to-frame luma change - the reference's| over the fast pan.
    double shimmer = 0;
    // FNV-1a over every frame read back: equal only for the same pixels.
    std::uint64_t checksum = 0xcbf29ce484222325ULL;
};

constexpr const char* kUsage =
    "usage: upscale-bench [--upscaler sgsr2,fsr3,taa|all] [--scale 50,67,80,100] [--display 3440x1360]\n"
    "                     [--frames 300] [--sharpness 0.8] [--still] [--no-opaque] [--json FILE] [--quality]\n"
    "                     [--framegen-quality]\n"
    "                     [--framegen fsr|own|camera] [--scatter-motion] [--dump-generated FILE]\n"
    "                     [--half-size-motion] [--coarse-flow]\n";

bool Parse(int argc, char** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const char* const value = i + 1 < argc ? argv[i + 1] : nullptr;
        const auto take = [&]() -> const char* {
            ++i;
            return value;
        };
        if (arg == "--still") {
            options.still = true;
        } else if (arg == "--quality") {
            options.quality = true;
        } else if (arg == "--framegen-quality") {
            options.framegen_quality = true;
        } else if (arg == "--no-opaque") {
            options.opaque = false;
        } else if (arg == "--scatter-motion") {
            options.scatter_motion = true;
        } else if (arg == "--half-size-motion") {
            options.half_size_motion = true;
        } else if (arg == "--coarse-flow") {
            options.coarse_flow = true;
        } else if (value == nullptr) {
            return false;
        } else if (arg == "--upscaler") {
            std::string_view list = take();
            if (list == "all") continue;
            options.kinds.clear();
            while (!list.empty()) {
                const std::size_t comma = list.find(',');
                const auto found =
                    std::ranges::find(kKinds, list.substr(0, comma), &std::pair<std::string_view, UpscalerKind>::first);
                if (found == std::end(kKinds)) return false;
                options.kinds.push_back(found->second);
                list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
            }
        } else if (arg == "--scale") {
            options.scales.clear();
            for (const char* at = take(); *at != '\0';) {
                char* end = nullptr;
                const long scale = std::strtol(at, &end, 10);
                if (end == at || scale < 10 || scale > 100) return false;
                options.scales.push_back(static_cast<int>(scale));
                at = *end == ',' ? end + 1 : end;
            }
        } else if (arg == "--display") {
            unsigned width = 0, height = 0;
            if (std::sscanf(take(), "%ux%u", &width, &height) != 2 || width == 0 || height == 0) return false;
            options.display = {width, height};
        } else if (arg == "--frames") {
            options.frames = std::atoi(take());
            if (options.frames < 1) return false;
        } else if (arg == "--sharpness") {
            options.sharpness = std::clamp(static_cast<float>(std::atof(take())), 0.0F, 1.0F);
            options.sharpness_given = true;
        } else if (arg == "--json") {
            options.json = take();
        } else if (arg == "--dump-generated") {
            options.dump_generated = take();
        } else if (arg == "--framegen") {
            options.framegen = take();
            if (options.framegen != "fsr" && options.framegen != "own" && options.framegen != "camera") return false;
        } else {
            return false;
        }
    }
    // Each only acts with frame generation.
    if (options.scatter_motion && options.framegen.empty() && !options.framegen_quality) return false;
    if (!options.dump_generated.empty() && options.framegen.empty()) return false;
    return !options.scales.empty();
}

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation memory = nullptr;
};

struct Stats {
    double median = 0, mean = 0, p90 = 0;
};

Stats Summarize(std::vector<double> values) {
    if (values.empty()) return {};
    std::ranges::sort(values);
    double sum = 0;
    for (double v : values) sum += v;
    const auto at = [&](double q) {
        return values[static_cast<std::size_t>(q * static_cast<double>(values.size() - 1))];
    };
    return {at(0.5), sum / static_cast<double>(values.size()), at(0.9)};
}

// Deterministic noise, so every run and build sees the same frame.
std::uint32_t Hash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    return x ^ (x >> 16);
}

double Luma(const std::uint8_t* p) { return 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]; }

// Over the luma of two RGBA8 images.
double LumaPsnr(const std::uint8_t* image, const std::uint8_t* reference, std::size_t pixels) {
    double error = 0;
    for (std::size_t i = 0; i < pixels; ++i) {
        const double d = Luma(image + i * 4) - Luma(reference + i * 4);
        error += d * d;
    }
    error /= static_cast<double>(pixels);
    return error <= 0 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / error);
}

// DrawAliased's A2B10G10R10 colour as RGBA8.
void Unpack(const std::uint32_t* colour, std::size_t pixels, std::uint8_t* out) {
    for (std::size_t i = 0; i < pixels; ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            const double v = static_cast<double>((colour[i] >> (10 * c)) & 1023U) / 1023.0;
            out[i * 4 + c] = static_cast<std::uint8_t>(std::lround(v * 255.0));
        }
        out[i * 4 + 3] = 255;
    }
}

float HalfToFloat(std::uint16_t half) {
    const std::uint32_t exponent = (half >> 10) & 31U;
    const float mantissa = static_cast<float>(half & 1023U);
    const float magnitude = exponent == 0    ? std::ldexp(mantissa, -24)
                            : exponent == 31 ? INFINITY
                                             : std::ldexp(1024.0F + mantissa, static_cast<int>(exponent) - 25);
    return (half & 0x8000U) != 0 ? -magnitude : magnitude;
}

class Bench {
public:
    bool Init() {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            std::fprintf(stderr, "upscale-bench: SDL: %s\n", SDL_GetError());
            return false;
        }
        auto device = graphics::VulkanDevice::Create();
        if (!device) {
            std::fprintf(stderr, "upscale-bench: %s\n", device.error().message.c_str());
            return false;
        }
        device_ = std::move(*device);
        const VkDevice vk = device_->device();
        VkCommandPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = device_->queue_family();
        vkCreateCommandPool(vk, &pool, nullptr, &pool_);
        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = pool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        vkAllocateCommandBuffers(vk, &allocate, &commands_);

        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device_->physical_device(), &properties);
        ns_per_tick_ = properties.limits.timestampPeriod;
        std::uint32_t families = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device_->physical_device(), &families, nullptr);
        std::vector<VkQueueFamilyProperties> family(families);
        vkGetPhysicalDeviceQueueFamilyProperties(device_->physical_device(), &families, family.data());
        const std::uint32_t bits = family[device_->queue_family()].timestampValidBits;
        if (bits == 0 || ns_per_tick_ <= 0.0) {
            std::fprintf(stderr, "upscale-bench: the queue has no timestamps\n");
            return false;
        }
        mask_ = bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1;
        VkQueryPoolCreateInfo query{};
        query.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        query.queryType = VK_QUERY_TYPE_TIMESTAMP;
        query.queryCount = kStamps;
        vkCreateQueryPool(vk, &query, nullptr, &stamps_);
        gpu_ = properties.deviceName;
        return true;
    }

    ~Bench() {
        if (device_ != nullptr) {
            const VkDevice vk = device_->device();
            vkDeviceWaitIdle(vk);
            DropImages();
            if (stamps_ != VK_NULL_HANDLE) vkDestroyQueryPool(vk, stamps_, nullptr);
            if (pool_ != VK_NULL_HANDLE) vkDestroyCommandPool(vk, pool_, nullptr);
        }
        device_.reset();
        SDL_Quit();
    }

    const std::string& gpu() const { return gpu_; }
    bool dump_failed() const { return dump_failed_; }
    Result<std::unique_ptr<Upscaler>> Make(UpscalerKind kind) { return Upscaler::Create(kind, *device_, queue_lock_); }

    // One upscaler at one size: each step's times over `frames`, after a warmup.
    bool Run(UpscalerKind kind, VkExtent2D render, const Options& options,
             std::map<std::string, std::vector<double>>& steps, std::vector<std::string>& order) {
        auto made = Make(kind);
        if (!made) {
            std::fprintf(stderr, "upscale-bench: %s: %s\n", UpscalerName(kind), made.error().message.c_str());
            return false;
        }
        Upscaler& upscaler = **made;
        std::unique_ptr<FrameGen> frame_gen;
        if (!options.framegen.empty()) {
            // Both modes take FSR 3.1's result and dilated scene.
            if (!upscaler.dilated()) {
                std::fprintf(stderr, "upscale-bench: --framegen needs --upscaler fsr3, not %s\n", UpscalerName(kind));
                return false;
            }
            auto generator = FrameGen::Create(*device_, queue_lock_);
            if (!generator) {
                std::fprintf(stderr, "upscale-bench: frame generation: %s\n", generator.error().message.c_str());
                return false;
            }
            frame_gen = std::move(*generator);
        }
        MakeScene(render, options.display);
        CameraHistory history;
        Camera camera;
        for (int frame = 0; frame < options.warmup + options.frames; ++frame) {
            const float x = options.still ? 0.0F : 0.02F * static_cast<float>(frame);
            // Reverse-Z with the client's 0.1 near plane, moved along x.
            const Matrix projection{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.1F, 0, 0, -1, 0};
            const Matrix move{1, 0, 0, -x, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            camera.view_projection = Multiply(projection, move);
            camera.position = {x, 0, 0};
            camera.jitter =
                JitterAt(static_cast<std::uint32_t>(frame), JitterPhases(render.width, options.display.width));

            Begin();
            std::vector<std::pair<const char*, std::uint32_t>> marks;
            std::uint32_t used = 0;
            const auto stamp = [&] {
                vkCmdWriteTimestamp2(commands_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, stamps_, used);
                return used++;
            };
            const std::uint32_t first = stamp();
            const auto step = [&](const char* name) {
                if (name != nullptr && used + 1 < kStamps)
                    marks.emplace_back(name, stamp());
                else if (name == nullptr)
                    marks.emplace_back(nullptr, stamp());
            };
            SceneInputs inputs;
            inputs.color = color_.view;
            inputs.depth = depth_.view;
            if (options.opaque) inputs.opaque = opaque_.view;
            inputs.render = render;
            inputs.display = options.display;
            inputs.camera = history.Next(camera);
            inputs.step = step;
            if (const Result<void> recorded = upscaler.Record(commands_, inputs); !recorded) {
                std::fprintf(stderr, "upscale-bench: %s\n", recorded.error().message.c_str());
                return false;
            }
            if (frame_gen != nullptr) {
                FrameGenInputs generated;
                generated.color_image = upscaler.result_image();
                generated.color = upscaler.result();
                generated.color_format = VK_FORMAT_R16G16B16A16_SFLOAT;
                generated.dilated = upscaler.dilated();
                // Cost-alike stand-ins: the same sizes and formats as the scene's own.
                if (options.framegen == "own" && generated.dilated) {
                    generated.depth = generated.dilated->depth;
                    generated.motion = generated.dilated->motion;
                    generated.dilated.reset();
                } else if (options.framegen == "camera") {
                    generated.dilated.reset();
                    generated.scene_depth = depth_.view;
                    generated.scene_depth_layout = inputs.depth_layout;
                }
                generated.scatter_motion = options.scatter_motion;
                generated.half_size_motion = options.half_size_motion;
                generated.coarse_flow = options.coarse_flow;
                generated.render = render;
                generated.display = options.display;
                generated.camera = inputs.camera;
                generated.step = step;
                if (const Result<void> recorded = frame_gen->Record(commands_, generated); !recorded) {
                    std::fprintf(stderr, "upscale-bench: %s\n", recorded.error().message.c_str());
                    return false;
                }
            }
            step("sharpen");
            Sharpen(upscaler, options);
            step(nullptr);
            const std::uint32_t last = stamp();
            Submit();

            if (frame < options.warmup) continue;
            std::vector<std::uint64_t> ticks(used);
            vkGetQueryPoolResults(device_->device(), stamps_, 0, used, ticks.size() * sizeof(std::uint64_t),
                                  ticks.data(), sizeof(std::uint64_t),
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
            for (std::size_t i = 0; i + 1 < marks.size(); ++i) {
                const std::string name = marks[i].first;
                if (!steps.contains(name)) order.push_back(name);
                steps[name].push_back(Ms(ticks[marks[i].second], ticks[marks[i + 1].second]));
            }
            if (!steps.contains("total")) order.push_back("total");
            steps["total"].push_back(Ms(ticks[first], ticks[last]));
        }
        if (frame_gen != nullptr && !options.dump_generated.empty()) {
            // One file a run when there are several, so none overwrites another.
            std::string path = options.dump_generated;
            if (options.kinds.size() * options.scales.size() > 1) {
                const auto named = std::ranges::find(kKinds, kind, &std::pair<std::string_view, UpscalerKind>::second);
                path += std::format("-{}-{}x{}", named->first, render.width, render.height);
            }
            if (!DumpGenerated(frame_gen->output_image(), options.display, path)) dump_failed_ = true;
        }
        return true;
    }

    bool DumpGenerated(VkImage image, VkExtent2D display, const std::string& path) {
        const std::vector<std::uint16_t> pixels = ReadGenerated(image, display);
        const std::size_t size = pixels.size() * sizeof(std::uint16_t);
        std::FILE* out = std::fopen(path.c_str(), "wb");
        const bool written = out != nullptr && size > 0 && std::fwrite(pixels.data(), 1, size, out) == size;
        if (out != nullptr) std::fclose(out);
        if (!written) std::fprintf(stderr, "upscale-bench: cannot write %s\n", path.c_str());
        return written;
    }

    // The generated frame's RGBA16F pixels; empty on failure.
    std::vector<std::uint16_t> ReadGenerated(VkImage image, VkExtent2D display) {
        const VkDeviceSize size = VkDeviceSize{display.width} * display.height * 8;
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = size;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo host{};
        host.usage = VMA_MEMORY_USAGE_AUTO;
        host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation memory = nullptr;
        VmaAllocationInfo mapped{};
        if (vmaCreateBuffer(device_->allocator(), &info, &host, &buffer, &memory, &mapped) != VK_SUCCESS) return {};
        Begin();
        Layout(commands_, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {display.width, display.height, 1};
        vkCmdCopyImageToBuffer(commands_, image, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &region);
        Submit();
        vmaInvalidateAllocation(device_->allocator(), memory, 0, VK_WHOLE_SIZE);
        const auto* const halves = static_cast<const std::uint16_t*>(mapped.pMappedData);
        std::vector<std::uint16_t> out(halves, halves + size / 2);
        vmaDestroyBuffer(device_->allocator(), buffer, memory);
        return out;
    }

    struct FrameGenQuality {
        // Luma PSNR against the scene drawn halfway between the two frames.
        double generated = 0;
        // The same for showing the newer frame again, the floor to beat.
        double repeated = 0;
    };

    std::optional<FrameGenQuality> MeasureFrameGen(const Options& options, float per_frame) {
        constexpr int kWarm = 4, kMeasured = 16;
        const VkExtent2D size = options.display;
        const std::size_t pixels = std::size_t{size.width} * size.height;
        auto made = FrameGen::Create(*device_, queue_lock_);
        if (!made) {
            std::fprintf(stderr, "upscale-bench: frame generation: %s\n", made.error().message.c_str());
            return std::nullopt;
        }
        FrameGen& frame_gen = **made;
        MakeQualityImages(size, size);
        auto* const colour = static_cast<std::uint32_t*>(upload_mapped_);
        auto* const depth = reinterpret_cast<float*>(colour + pixels);
        std::vector<std::uint8_t> current(pixels * 4), truth(pixels * 4), generated(pixels * 4);
        std::vector<std::uint32_t> truth_colour(pixels);
        std::vector<float> truth_depth(pixels);
        CameraHistory history;
        FrameGenQuality out;
        for (int n = 0; n < kWarm + kMeasured; ++n) {
            const float x = per_frame * static_cast<float>(n);
            bench::DrawAliased({size.width, size.height, x, {}}, colour, depth);
            Unpack(colour, pixels, current.data());
            Camera camera;
            const Matrix projection{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.1F, 0, 0, -1, 0};
            const Matrix move{1, 0, 0, -x, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            camera.view_projection = Multiply(projection, move);
            camera.position = {x, 0, 0};
            Begin();
            Upload(size);
            Layout(commands_, color_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_IMAGE_LAYOUT_GENERAL);
            FrameGenInputs inputs;
            inputs.color_image = color_.image;
            inputs.color = color_.view;
            inputs.color_format = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
            inputs.scene_depth = depth_.view;
            inputs.render = size;
            inputs.display = size;
            inputs.camera = history.Next(camera);
            inputs.scatter_motion = options.scatter_motion;
            inputs.half_size_motion = options.half_size_motion;
            inputs.coarse_flow = options.coarse_flow;
            if (const Result<void> recorded = frame_gen.Record(commands_, inputs); !recorded) {
                std::fprintf(stderr, "upscale-bench: %s\n", recorded.error().message.c_str());
                Submit();
                return std::nullopt;
            }
            Layout(commands_, color_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            Submit();
            if (n < kWarm) continue;
            const std::vector<std::uint16_t> halves = ReadGenerated(frame_gen.output_image(), size);
            if (halves.size() != pixels * 4) {
                std::fprintf(stderr, "upscale-bench: cannot read the generated frame back\n");
                return std::nullopt;
            }
            for (std::size_t i = 0; i < pixels * 4; ++i) {
                const float v = (i % 4 == 3) ? 1.0F : std::clamp(HalfToFloat(halves[i]), 0.0F, 1.0F);
                generated[i] = static_cast<std::uint8_t>(std::lround(v * 255.0F));
            }
            bench::DrawAliased({size.width, size.height, x - 0.5F * per_frame, {}}, truth_colour.data(),
                               truth_depth.data());
            Unpack(truth_colour.data(), pixels, truth.data());
            out.generated += LumaPsnr(generated.data(), truth.data(), pixels) / kMeasured;
            out.repeated += LumaPsnr(current.data(), truth.data(), pixels) / kMeasured;
        }
        vkDeviceWaitIdle(device_->device());
        return out;
    }

    // Converges on a still camera, then pans; null measures the aliased frame.
    Quality Measure(Upscaler* upscaler, VkExtent2D render, const Options& options) {
        constexpr int kWarm = 64, kMeasured = 16, kGrid = 8;
        constexpr float kPanPerFrame = 0.004F;
        const VkExtent2D display = options.display;
        MakeQualityImages(render, display);
        const std::size_t render_pixels = std::size_t{render.width} * render.height;
        const std::size_t display_pixels = std::size_t{display.width} * display.height;
        const std::uint32_t phases = JitterPhases(render.width, display.width);
        auto* const colour = static_cast<std::uint32_t*>(upload_mapped_);
        auto* const depth = reinterpret_cast<float*>(colour + render_pixels);
        const auto* const shown = static_cast<const std::uint8_t*>(readback_mapped_);

        const auto psnr = [&](const std::uint8_t* image, const std::vector<std::uint8_t>& reference) {
            return LumaPsnr(image, reference.data(), display_pixels);
        };
        // The aliased frame as 8-bit RGBA, for the no-AA row.
        std::vector<std::uint8_t> plain(display_pixels * 4);
        const auto unpack = [&] {
            Unpack(colour, display_pixels, plain.data());
            return plain.data();
        };

        CameraHistory history;
        std::uint64_t checksum = Quality{}.checksum;
        const auto frame = [&](int n, float camera_x) -> const std::uint8_t* {
            bench::Shot shot{render.width, render.height, camera_x, {}};
            if (upscaler != nullptr) shot.jitter = JitterAt(static_cast<std::uint32_t>(n), phases);
            bench::DrawAliased(shot, colour, depth);
            if (upscaler == nullptr) return unpack();
            Camera camera;
            const Matrix projection{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.1F, 0, 0, -1, 0};
            const Matrix move{1, 0, 0, -camera_x, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            camera.view_projection = Multiply(projection, move);
            camera.position = {camera_x, 0, 0};
            camera.jitter = shot.jitter;
            Begin();
            Upload(render);
            SceneInputs inputs;
            inputs.color = color_.view;
            inputs.depth = depth_.view;
            inputs.render = render;
            inputs.display = display;
            inputs.camera = history.Next(camera);
            if (const Result<void> recorded = upscaler->Record(commands_, inputs); !recorded) {
                std::fprintf(stderr, "upscale-bench: %s\n", recorded.error().message.c_str());
            }
            Options plain_draw = options;
            if (!options.sharpness_given) plain_draw.sharpness = 0.0F;
            Sharpen(*upscaler, plain_draw);
            ReadBack(display);
            Submit();
            vmaInvalidateAllocation(device_->allocator(), readback_memory_, 0, VK_WHOLE_SIZE);
            for (std::size_t i = 0; i < display_pixels * 4; ++i) checksum = (checksum ^ shown[i]) * 0x100000001b3ULL;
            return shown;
        };

        Quality out;
        const std::vector<std::uint8_t> still = bench::DrawReference({display.width, display.height, 0.0F, {}}, kGrid);
        std::vector<double> sum(display_pixels), squares(display_pixels);
        int n = 0;
        for (; n < kWarm; ++n) frame(n, 0.0F);
        for (int i = 0; i < kMeasured; ++i, ++n) {
            const std::uint8_t* image = frame(n, 0.0F);
            out.still_psnr += psnr(image, still) / kMeasured;
            for (std::size_t p = 0; p < display_pixels; ++p) {
                const double l = Luma(image + p * 4);
                sum[p] += l;
                squares[p] += l * l;
            }
        }
        for (std::size_t p = 0; p < display_pixels; ++p) {
            const double mean = sum[p] / kMeasured;
            out.flicker += std::sqrt(std::max(0.0, squares[p] / kMeasured - mean * mean));
        }
        out.flicker /= static_cast<double>(display_pixels);
        const auto pan = [&](float per_frame, float start, double* shimmer) {
            double sum_psnr = 0;
            std::vector<std::uint8_t> last_image, last_reference;
            for (int i = 0; i < kWarm / 2; ++i, ++n) frame(n, start + per_frame * static_cast<float>(i));
            for (int i = kWarm / 2; i < kWarm / 2 + kMeasured; ++i, ++n) {
                const float x = start + per_frame * static_cast<float>(i);
                const std::uint8_t* image = frame(n, x);
                std::vector<std::uint8_t> copy(image, image + display_pixels * 4);
                std::vector<std::uint8_t> reference =
                    bench::DrawReference({display.width, display.height, x, {}}, kGrid);
                sum_psnr += psnr(copy.data(), reference);
                if (shimmer != nullptr && !last_image.empty()) {
                    double change = 0;
                    for (std::size_t p = 0; p < display_pixels; ++p) {
                        const double ours = Luma(&copy[p * 4]) - Luma(&last_image[p * 4]);
                        const double truth = Luma(&reference[p * 4]) - Luma(&last_reference[p * 4]);
                        change += std::abs(ours - truth);
                    }
                    *shimmer += change / static_cast<double>(display_pixels) / (kMeasured - 1);
                }
                last_image = std::move(copy);
                last_reference = std::move(reference);
            }
            return sum_psnr / kMeasured;
        };
        out.moving_psnr = pan(kPanPerFrame, 0.0F, nullptr);
        out.fast_psnr = pan(8.0F * kPanPerFrame, 0.2F, &out.shimmer);
        out.checksum = checksum;
        return out;
    }

private:
    static constexpr std::uint32_t kStamps = 64;

    void MakeQualityImages(VkExtent2D render, VkExtent2D display) {
        vkDeviceWaitIdle(device_->device());
        DropImages();
        constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        // Frame generation copies its input colour too.
        color_ = Make(render, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT);
        depth_ = Make(render, VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT);
        target_ =
            Make(display, VK_FORMAT_R8G8B8A8_UNORM,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        const auto buffer = [&](VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& made, VmaAllocation& memory,
                                void*& mapped) {
            VkBufferCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            info.size = size;
            info.usage = usage;
            VmaAllocationCreateInfo host{};
            host.usage = VMA_MEMORY_USAGE_AUTO;
            host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
            VmaAllocationInfo info_out{};
            vmaCreateBuffer(device_->allocator(), &info, &host, &made, &memory, &info_out);
            mapped = info_out.pMappedData;
        };
        buffer(std::size_t{render.width} * render.height * 8, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, upload_, upload_memory_,
               upload_mapped_);
        buffer(std::size_t{display.width} * display.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, readback_,
               readback_memory_, readback_mapped_);
        Begin();
        Layout(commands_, color_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Layout(commands_, depth_.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Layout(commands_, target_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        Submit();
    }

    void Upload(VkExtent2D render) {
        vmaFlushAllocation(device_->allocator(), upload_memory_, 0, VK_WHOLE_SIZE);
        const auto copy = [&](const Image& image, VkImageAspectFlags aspect, VkDeviceSize offset) {
            Layout(commands_, image.image, aspect, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkBufferImageCopy region{};
            region.bufferOffset = offset;
            region.imageSubresource = {aspect, 0, 0, 1};
            region.imageExtent = {render.width, render.height, 1};
            vkCmdCopyBufferToImage(commands_, upload_, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            Layout(commands_, image.image, aspect, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        };
        copy(color_, VK_IMAGE_ASPECT_COLOR_BIT, 0);
        copy(depth_, VK_IMAGE_ASPECT_DEPTH_BIT, std::size_t{render.width} * render.height * 4);
    }

    void ReadBack(VkExtent2D display) {
        Layout(commands_, target_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {display.width, display.height, 1};
        vkCmdCopyImageToBuffer(commands_, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_, 1, &region);
        Layout(commands_, target_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }

    double Ms(std::uint64_t from, std::uint64_t to) const {
        return static_cast<double>((to - from) & mask_) * ns_per_tick_ / 1e6;
    }

    Image Make(VkExtent2D size, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect) {
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {size.width, size.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = usage;
        VmaAllocationCreateInfo allocation{};
        allocation.usage = VMA_MEMORY_USAGE_AUTO;
        Image out;
        vmaCreateImage(device_->allocator(), &info, &allocation, &out.image, &out.memory, nullptr);
        VkImageViewCreateInfo view{};
        view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view.image = out.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format;
        view.subresourceRange = {aspect, 0, 1, 0, 1};
        vkCreateImageView(device_->device(), &view, nullptr, &out.view);
        return out;
    }

    void DropImages() {
        if (upload_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_->allocator(), upload_, upload_memory_);
        if (readback_ != VK_NULL_HANDLE) vmaDestroyBuffer(device_->allocator(), readback_, readback_memory_);
        upload_ = readback_ = VK_NULL_HANDLE;
        for (Image* image : {&color_, &opaque_, &depth_, &target_}) {
            if (image->image == VK_NULL_HANDLE) continue;
            vkDestroyImageView(device_->device(), image->view, nullptr);
            vmaDestroyImage(device_->allocator(), image->image, image->memory);
            *image = {};
        }
    }

    static void Layout(VkCommandBuffer commands, VkImage image, VkImageAspectFlags aspect, VkImageLayout from,
                       VkImageLayout to) {
        VkImageMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {aspect, 0, 1, 0, 1};
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
    }

    // Noisy colour over a gradient and depth in blocks at different distances,
    // so there are edges to find. One block in ten has something see-through
    // drawn over it: there the opaque scene is darker.
    void MakeScene(VkExtent2D render, VkExtent2D display) {
        vkDeviceWaitIdle(device_->device());
        DropImages();
        constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        color_ = Make(render, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
        opaque_ = Make(render, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
        depth_ = Make(render, VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT);
        target_ =
            Make(display, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);

        const std::size_t pixels = std::size_t{render.width} * render.height;
        VkBufferCreateInfo buffer{};
        buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer.size = pixels * 4 * 3;
        buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo host{};
        host.usage = VMA_MEMORY_USAGE_AUTO;
        host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VkBuffer staging = VK_NULL_HANDLE;
        VmaAllocation staging_memory = nullptr;
        VmaAllocationInfo mapped{};
        vmaCreateBuffer(device_->allocator(), &buffer, &host, &staging, &staging_memory, &mapped);
        auto* const words = static_cast<std::uint32_t*>(mapped.pMappedData);
        const auto pack = [](float r, float g, float b) {
            const auto c = [](float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0F, 1.0F) * 1023.0F); };
            return c(r) | (c(g) << 10) | (c(b) << 20) | (3U << 30);
        };
        for (std::uint32_t y = 0; y < render.height; ++y) {
            for (std::uint32_t x = 0; x < render.width; ++x) {
                const std::size_t i = std::size_t{y} * render.width + x;
                const float noise = static_cast<float>(Hash(static_cast<std::uint32_t>(i)) & 255U) / 255.0F;
                const float u = static_cast<float>(x) / static_cast<float>(render.width);
                const float v = static_cast<float>(y) / static_cast<float>(render.height);
                words[i] = pack(0.6F * u + 0.4F * noise, 0.6F * v + 0.3F * noise, 0.5F + 0.3F * noise);
                const std::uint32_t block = Hash((x / 64) * 977U + (y / 48)) % 100U;
                words[pixels + i] = block % 10U == 0 ? pack(0.5F * u, 0.5F * v, 0.4F) : words[i];
                const float distance = 1.0F + static_cast<float>(block);
                const float depth = 0.1F / distance;
                std::memcpy(&words[2 * pixels + i], &depth, sizeof depth);
            }
        }
        Begin();
        for (const Image* image : {&color_, &opaque_}) {
            Layout(commands_, image->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        }
        Layout(commands_, depth_.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const auto copy = [&](const Image& image, VkImageAspectFlags aspect, std::size_t offset) {
            VkBufferImageCopy region{};
            region.bufferOffset = offset;
            region.imageSubresource = {aspect, 0, 0, 1};
            region.imageExtent = {render.width, render.height, 1};
            vkCmdCopyBufferToImage(commands_, staging, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            Layout(commands_, image.image, aspect, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        };
        copy(color_, VK_IMAGE_ASPECT_COLOR_BIT, 0);
        copy(opaque_, VK_IMAGE_ASPECT_COLOR_BIT, pixels * 4);
        copy(depth_, VK_IMAGE_ASPECT_DEPTH_BIT, pixels * 8);
        Layout(commands_, target_.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        Submit();
        vmaDestroyBuffer(device_->allocator(), staging, staging_memory);
    }

    // The game's sharpen: SA-RCAS drawn over the whole display.
    void Sharpen(Upscaler& upscaler, const Options& options) {
        VkRenderingAttachmentInfo attachment{};
        attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachment.imageView = target_.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea.extent = options.display;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands_, &rendering);
        DrawTarget target;
        target.colors[0] = VK_FORMAT_R8G8B8A8_UNORM;
        target.color_count = 1;
        target.sharpness = options.sharpness;
        const VkViewport viewport{
            0, 0, static_cast<float>(options.display.width), static_cast<float>(options.display.height), 0, 1};
        if (const Result<void> drawn = upscaler.Draw(commands_, target, viewport, {{0, 0}, options.display}); !drawn) {
            std::fprintf(stderr, "upscale-bench: %s\n", drawn.error().message.c_str());
        }
        vkCmdEndRendering(commands_);
    }

    void Begin() {
        vkResetCommandBuffer(commands_, 0);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(commands_, &begin);
        vkCmdResetQueryPool(commands_, stamps_, 0, kStamps);
    }

    // Waits, so a slot's descriptors are free again for the next frame.
    void Submit() {
        vkEndCommandBuffer(commands_);
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands_;
        const std::lock_guard guard(queue_lock_);
        vkQueueSubmit(device_->queue(), 1, &submit, VK_NULL_HANDLE);
        vkQueueWaitIdle(device_->queue());
    }

    std::unique_ptr<graphics::VulkanDevice> device_;
    std::mutex queue_lock_;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    VkCommandBuffer commands_ = VK_NULL_HANDLE;
    VkQueryPool stamps_ = VK_NULL_HANDLE;
    double ns_per_tick_ = 0;
    std::uint64_t mask_ = 0;
    std::string gpu_;
    Image color_, opaque_, depth_, target_;
    bool dump_failed_ = false;
    VkBuffer upload_ = VK_NULL_HANDLE, readback_ = VK_NULL_HANDLE;
    VmaAllocation upload_memory_ = nullptr, readback_memory_ = nullptr;
    void* upload_mapped_ = nullptr;
    void* readback_mapped_ = nullptr;
};

}  // namespace
}  // namespace nightcap::upscale

int main(int argc, char** argv) {
    using namespace nightcap::upscale;
    Options options;
    if (!Parse(argc, argv, options)) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    Bench bench;
    if (!bench.Init()) return 1;
    std::printf("%s, display %ux%u, %d frames after %d to warm up, sharpness %.2f, camera %s\n", bench.gpu().c_str(),
                options.display.width, options.display.height, options.frames, options.warmup, options.sharpness,
                options.still ? "still" : "moving");
    if (options.framegen_quality) {
        std::printf("\n  %-14s %12s %12s  (%s)\n", "pan", "generated dB", "repeated dB",
                    options.scatter_motion ? "FSR 3.1 scatter" : "gather");
        for (const auto& [name, per_frame] : {std::pair{"slow", 0.004F}, std::pair{"fast", 0.032F}}) {
            const std::optional<Bench::FrameGenQuality> q = bench.MeasureFrameGen(options, per_frame);
            if (!q) return 1;
            std::printf("  %-14s %12.2f %12.2f\n", name, q->generated, q->repeated);
            std::fflush(stdout);
        }
        return 0;
    }
    if (options.quality) {
        std::printf("\n  %-24s %8s %8s %8s %8s %8s %8s\n", "method", "scale", "still dB", "flicker", "pan dB",
                    "fast dB", "shimmer");
        for (const int scale : options.scales) {
            const auto scaled = [scale](std::uint32_t size) {
                return static_cast<std::uint32_t>(std::lround(static_cast<double>(size) * scale / 100.0));
            };
            const VkExtent2D render{scaled(options.display.width), scaled(options.display.height)};
            const auto row = [&](const char* name, Upscaler* upscaler) {
                const Quality q = bench.Measure(upscaler, render, options);
                std::printf("  %-24s %7d%% %8.2f %8.3f %8.2f %8.2f %8.3f  frames %016llx\n", name, scale, q.still_psnr,
                            q.flicker, q.moving_psnr, q.fast_psnr, q.shimmer,
                            static_cast<unsigned long long>(q.checksum));
                std::fflush(stdout);
            };
            if (scale == 100) row("no anti-aliasing", nullptr);
            for (const UpscalerKind kind : options.kinds) {
                if (!Runs(kind, scale)) continue;
                auto made = bench.Make(kind);
                if (!made) {
                    std::fprintf(stderr, "upscale-bench: %s\n", made.error().message.c_str());
                    return 1;
                }
                row(UpscalerName(kind), made->get());
            }
        }
        return 0;
    }
    std::string json = "[";
    bool ok = true;
    for (const UpscalerKind kind : options.kinds) {
        for (const int scale : options.scales) {
            if (!Runs(kind, scale)) continue;
            const auto scaled = [scale](std::uint32_t size) {
                return static_cast<std::uint32_t>(std::lround(static_cast<double>(size) * scale / 100.0));
            };
            const VkExtent2D render{scaled(options.display.width), scaled(options.display.height)};
            std::map<std::string, std::vector<double>> steps;
            std::vector<std::string> order;
            if (!bench.Run(kind, render, options, steps, order)) {
                ok = false;
                continue;
            }
            std::printf("\n%s %d%%  %ux%u -> %ux%u\n  %-20s %8s %8s %8s\n", UpscalerName(kind), scale, render.width,
                        render.height, options.display.width, options.display.height, "step (ms)", "median", "mean",
                        "p90");
            if (json.size() > 1) json += ",";
            json += std::format(R"({{"upscaler":"{}","scale":{},"render":[{},{}],"display":[{},{}],"steps":{{)",
                                UpscalerName(kind), scale, render.width, render.height, options.display.width,
                                options.display.height);
            bool first = true;
            for (const std::string& name : order) {
                const Stats s = Summarize(steps[name]);
                std::printf("  %-20s %8.3f %8.3f %8.3f\n", name.c_str(), s.median, s.mean, s.p90);
                json += std::format(R"({}"{}":{{"median":{:.4f},"mean":{:.4f},"p90":{:.4f}}})", first ? "" : ",", name,
                                    s.median, s.mean, s.p90);
                first = false;
            }
            json += "}}";
        }
    }
    json += "]\n";
    if (!options.json.empty()) {
        if (std::FILE* out = std::fopen(options.json.c_str(), "w")) {
            std::fputs(json.c_str(), out);
            std::fclose(out);
        } else {
            std::fprintf(stderr, "upscale-bench: cannot write %s\n", options.json.c_str());
            ok = false;
        }
    }
    if (bench.dump_failed()) ok = false;
    return ok ? 0 : 1;
}
