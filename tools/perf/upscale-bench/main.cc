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
    // The same, of a character that moves on its own or with the camera.
    bool walker = false;
    // Gives the character's own motion, as the game's character pass does.
    bool motion = false;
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

// RMS luma error, 0-255, on the walker and on the 24 pixels either side of it,
// where a trail would show.
struct WalkerCase {
    const char* name;
    float camera_step, walker_step, sway;
    double body = 0, beside = 0;
};
using WalkerCases = std::array<WalkerCase, 5>;
// Steps are in world units a frame: 0.02 is 4.3 pixels at 1720 wide.
constexpr WalkerCases kWalkerCases{
    {{"stands", 0, 0, 0},
     {"walks", 0, 0.02F, 0},
     {"idles", 0, 0, 0.01F},
     {"followed", 0.02F, 0.02F, 0},
     {"passed", 0.02F, 0, 0}}};

constexpr const char* kUsage =
    "usage: upscale-bench [--upscaler sgsr2,fsr3,taa|all] [--scale 50,67,80,100] [--display 3440x1360]\n"
    "                     [--frames 300] [--sharpness 0.8] [--still] [--no-opaque] [--json FILE] [--quality]\n"
    "                     [--walker] [--motion]\n";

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
        } else if (arg == "--walker") {
            options.walker = true;
        } else if (arg == "--motion") {
            options.motion = true;
        } else if (arg == "--no-opaque") {
            options.opaque = false;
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
        } else {
            return false;
        }
    }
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
            if (options.motion) inputs.own_motion = motion_.view;
            inputs.render = render;
            inputs.display = options.display;
            inputs.camera = history.Next(camera);
            inputs.step = step;
            if (const Result<void> recorded = upscaler.Record(commands_, inputs); !recorded) {
                std::fprintf(stderr, "upscale-bench: %s\n", recorded.error().message.c_str());
                return false;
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
        return true;
    }

    // Converges on a still camera, then pans; null measures the aliased frame.
    // `walkers` scores those cases instead; `alone` drops history every frame.
    Quality Measure(Upscaler* upscaler, VkExtent2D render, const Options& options, WalkerCases* walkers = nullptr,
                    bool alone = false) {
        constexpr int kWarm = 64, kMeasured = 16, kGrid = 8;
        constexpr int kWalkerWarm = 40, kWalkerMeasured = 8;
        constexpr std::uint32_t kBeside = 24;
        constexpr float kPanPerFrame = 0.004F;
        const VkExtent2D display = options.display;
        MakeQualityImages(render, display);
        const std::size_t render_pixels = std::size_t{render.width} * render.height;
        const std::size_t display_pixels = std::size_t{display.width} * display.height;
        const std::uint32_t phases = JitterPhases(render.width, display.width);
        auto* const colour = static_cast<std::uint32_t*>(upload_mapped_);
        auto* const depth = reinterpret_cast<float*>(colour + render_pixels);
        auto* const motion = reinterpret_cast<std::uint16_t*>(depth + render_pixels);
        const auto* const shown = static_cast<const std::uint8_t*>(readback_mapped_);

        const auto luma = [](const std::uint8_t* p) { return 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]; };
        const auto psnr = [&](const std::uint8_t* image, const std::vector<std::uint8_t>& reference) {
            double error = 0;
            for (std::size_t i = 0; i < display_pixels; ++i) {
                const double d = luma(image + i * 4) - luma(&reference[i * 4]);
                error += d * d;
            }
            error /= static_cast<double>(display_pixels);
            return error <= 0 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / error);
        };
        // The aliased frame as 8-bit RGBA, for the no-AA row.
        std::vector<std::uint8_t> plain(display_pixels * 4);
        const auto unpack = [&] {
            for (std::size_t i = 0; i < display_pixels; ++i) {
                for (std::size_t c = 0; c < 3; ++c) {
                    const double v = static_cast<double>((colour[i] >> (10 * c)) & 1023U) / 1023.0;
                    plain[i * 4 + c] = static_cast<std::uint8_t>(std::lround(v * 255.0));
                }
                plain[i * 4 + 3] = 255;
            }
            return plain.data();
        };

        CameraHistory history;
        std::uint64_t checksum = Quality{}.checksum;
        const auto frame = [&](int n, float camera_x, std::optional<float> walker = {}, float camera_moved = 0.0F,
                               float walker_moved = 0.0F) -> const std::uint8_t* {
            bench::Shot shot{render.width, render.height, camera_x, {}, walker, camera_moved, walker_moved};
            if (upscaler != nullptr) shot.jitter = JitterAt(static_cast<std::uint32_t>(n), phases);
            bench::DrawAliased(shot, colour, depth, motion);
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
            if (options.motion) inputs.own_motion = motion_.view;
            inputs.render = render;
            inputs.display = display;
            if (alone) history.Forget();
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
        if (walkers != nullptr) {
            int n = 0;
            for (WalkerCase& c : *walkers) {
                double body = 0, beside = 0;
                std::size_t body_pixels = 0, beside_pixels = 0;
                const auto walker_at = [&c](float t) { return c.walker_step * t + c.sway * std::sin(0.8F * t); };
                for (int i = 0; i < kWalkerWarm + kWalkerMeasured; ++i, ++n) {
                    const float t = static_cast<float>(i);
                    const float x = c.camera_step * t;
                    const float walker = walker_at(t);
                    const std::uint8_t* image = frame(n, x, walker, i == 0 ? 0.0F : c.camera_step,
                                                      i == 0 ? 0.0F : walker - walker_at(t - 1.0F));
                    if (i < kWalkerWarm) continue;
                    // The same for every upscaler and scale.
                    std::vector<std::uint8_t>& truth = walker_references_[n];
                    if (truth.empty()) {
                        truth = bench::DrawReference({display.width, display.height, x, {}, walker}, kGrid);
                    }
                    for (std::uint32_t y = 0; y < display.height; ++y) {
                        const std::uint8_t* row = &truth[std::size_t{y} * display.width * 4];
                        std::uint32_t first = display.width, last = 0;
                        for (std::uint32_t px = 0; px < display.width; ++px) {
                            if (row[px * 4 + 3] == 0) continue;
                            first = std::min(first, px);
                            last = px;
                        }
                        if (first == display.width) continue;
                        const std::uint32_t from = first > kBeside ? first - kBeside : 0;
                        for (std::uint32_t px = from; px < std::min(last + kBeside + 1, display.width); ++px) {
                            const double d =
                                luma(image + (std::size_t{y} * display.width + px) * 4) - luma(row + px * 4);
                            const bool on = px >= first && px <= last;
                            (on ? body : beside) += d * d;
                            ++(on ? body_pixels : beside_pixels);
                        }
                    }
                }
                c.body = std::sqrt(body / static_cast<double>(std::max<std::size_t>(body_pixels, 1)));
                c.beside = std::sqrt(beside / static_cast<double>(std::max<std::size_t>(beside_pixels, 1)));
            }
            return out;
        }
        const std::vector<std::uint8_t> still = bench::DrawReference({display.width, display.height, 0.0F, {}}, kGrid);
        std::vector<double> sum(display_pixels), squares(display_pixels);
        int n = 0;
        for (; n < kWarm; ++n) frame(n, 0.0F);
        for (int i = 0; i < kMeasured; ++i, ++n) {
            const std::uint8_t* image = frame(n, 0.0F);
            out.still_psnr += psnr(image, still) / kMeasured;
            for (std::size_t p = 0; p < display_pixels; ++p) {
                const double l = luma(image + p * 4);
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
                        const double ours = luma(&copy[p * 4]) - luma(&last_image[p * 4]);
                        const double truth = luma(&reference[p * 4]) - luma(&last_reference[p * 4]);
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
        color_ = Make(render, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
        depth_ = Make(render, VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT);
        motion_ = Make(render, VK_FORMAT_R16G16B16A16_SFLOAT, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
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
        buffer(std::size_t{render.width} * render.height * 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, upload_,
               upload_memory_, upload_mapped_);
        buffer(std::size_t{display.width} * display.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, readback_,
               readback_memory_, readback_mapped_);
        Begin();
        for (const Image* image : {&color_, &motion_}) {
            Layout(commands_, image->image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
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
        copy(motion_, VK_IMAGE_ASPECT_COLOR_BIT, std::size_t{render.width} * render.height * 8);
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
        for (Image* image : {&color_, &opaque_, &depth_, &motion_, &target_}) {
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
    // drawn over it: there the opaque scene is darker. One in six moved on its own.
    void MakeScene(VkExtent2D render, VkExtent2D display) {
        vkDeviceWaitIdle(device_->device());
        DropImages();
        constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        color_ = Make(render, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
        opaque_ = Make(render, VK_FORMAT_A2B10G10R10_UNORM_PACK32, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
        depth_ = Make(render, VK_FORMAT_D32_SFLOAT, kSampled, VK_IMAGE_ASPECT_DEPTH_BIT);
        motion_ = Make(render, VK_FORMAT_R16G16B16A16_SFLOAT, kSampled, VK_IMAGE_ASPECT_COLOR_BIT);
        target_ =
            Make(display, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);

        const std::size_t pixels = std::size_t{render.width} * render.height;
        VkBufferCreateInfo buffer{};
        buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer.size = pixels * 4 * 5;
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
                const std::array<std::uint16_t, 4> motion{
                    bench::ToHalf(block % 6U == 0 ? 0.002F : 0.0F), 0, bench::ToHalf(block % 6U == 0 ? depth : 0.0F),
                    0};
                std::memcpy(&words[3 * pixels + 2 * i], motion.data(), sizeof motion);
            }
        }
        Begin();
        for (const Image* image : {&color_, &opaque_, &motion_}) {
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
        copy(motion_, VK_IMAGE_ASPECT_COLOR_BIT, pixels * 12);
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
    Image color_, opaque_, depth_, motion_, target_;
    VkBuffer upload_ = VK_NULL_HANDLE, readback_ = VK_NULL_HANDLE;
    VmaAllocation upload_memory_ = nullptr, readback_memory_ = nullptr;
    void* upload_mapped_ = nullptr;
    void* readback_mapped_ = nullptr;
    std::map<int, std::vector<std::uint8_t>> walker_references_;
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
    if (options.walker) {
        std::printf("\n  body/beside RMS error    %5s", "scale");
        for (const WalkerCase& c : kWalkerCases) std::printf(" %13s", c.name);
        std::printf("\n");
        for (const int scale : options.scales) {
            const auto scaled = [scale](std::uint32_t size) {
                return static_cast<std::uint32_t>(std::lround(static_cast<double>(size) * scale / 100.0));
            };
            const VkExtent2D render{scaled(options.display.width), scaled(options.display.height)};
            for (const UpscalerKind kind : options.kinds) {
                if (!Runs(kind, scale)) continue;
                for (const bool alone : {false, true}) {
                    auto made = bench.Make(kind);
                    if (!made) {
                        std::fprintf(stderr, "upscale-bench: %s\n", made.error().message.c_str());
                        return 1;
                    }
                    WalkerCases cases = kWalkerCases;
                    bench.Measure(made->get(), render, options, &cases, alone);
                    std::printf("  %-10s%-15s%4d%%", UpscalerName(kind), alone ? "no history" : "", scale);
                    for (const WalkerCase& c : cases) std::printf("  %5.2f/%5.2f", c.body, c.beside);
                    std::printf("\n");
                    std::fflush(stdout);
                }
            }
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
    return ok ? 0 : 1;
}
