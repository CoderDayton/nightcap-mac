// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Runs SGSR 2 and FSR 3.1 on a fixed synthetic frame and prints the GPU time
// of each step: the same work as in game, without the client.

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
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/upscale/camera.h"
#include "nightcap/upscale/fsr3.h"
#include "nightcap/upscale/upscaler.h"

namespace nightcap::upscale {
namespace {

struct Options {
  std::vector<UpscalerKind> kinds{UpscalerKind::kSgsr2, UpscalerKind::kFsr3};
  std::vector<int> scales{50, 67, 80};
  VkExtent2D display{3440, 1360};
  int frames = 300;
  int warmup = 30;
  float sharpness = 0.8F;
  bool still = false;
  bool opaque = true;
  std::string json;
};

constexpr const char* kUsage =
    "usage: upscale-bench [--upscaler sgsr2|fsr3|all] [--scale 50,67,80] [--display 3440x1360]\n"
    "                     [--frames 300] [--sharpness 0.8] [--still] [--no-opaque] [--json FILE]\n";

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
    } else if (arg == "--no-opaque") {
      options.opaque = false;
    } else if (value == nullptr) {
      return false;
    } else if (arg == "--upscaler") {
      const std::string_view kind = take();
      if (kind == "sgsr2") options.kinds = {UpscalerKind::kSgsr2};
      else if (kind == "fsr3") options.kinds = {UpscalerKind::kFsr3};
      else if (kind != "all") return false;
    } else if (arg == "--scale") {
      options.scales.clear();
      for (const char* at = take(); *at != '\0';) {
        char* end = nullptr;
        const long scale = std::strtol(at, &end, 10);
        if (end == at || scale < 10 || scale > 99) return false;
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
  const auto at = [&](double q) { return values[static_cast<std::size_t>(q * static_cast<double>(values.size() - 1))]; };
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

  // One upscaler at one size: each step's times over `frames`, after a warmup.
  bool Run(UpscalerKind kind, VkExtent2D render, const Options& options,
           std::map<std::string, std::vector<double>>& steps, std::vector<std::string>& order) {
    auto made = Upscaler::Create(kind, *device_, queue_lock_);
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
      camera.jitter = JitterAt(static_cast<std::uint32_t>(frame), JitterPhases(render.width, options.display.width));

      Begin();
      std::vector<std::pair<const char*, std::uint32_t>> marks;
      std::uint32_t used = 0;
      const auto stamp = [&] {
        vkCmdWriteTimestamp2(commands_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, stamps_, used);
        return used++;
      };
      const std::uint32_t first = stamp();
      const auto step = [&](const char* name) {
        if (name != nullptr && used + 1 < kStamps) marks.emplace_back(name, stamp());
        else if (name == nullptr) marks.emplace_back(nullptr, stamp());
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
      step("sharpen");
      Sharpen(upscaler, options);
      step(nullptr);
      const std::uint32_t last = stamp();
      Submit();

      if (frame < options.warmup) continue;
      std::vector<std::uint64_t> ticks(used);
      vkGetQueryPoolResults(device_->device(), stamps_, 0, used, ticks.size() * sizeof(std::uint64_t), ticks.data(),
                            sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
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

 private:
  static constexpr std::uint32_t kStamps = 64;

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
    target_ = Make(display, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);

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
    const VkViewport viewport{0, 0, static_cast<float>(options.display.width),
                              static_cast<float>(options.display.height), 0, 1};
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
  std::string json = "[";
  bool ok = true;
  for (const UpscalerKind kind : options.kinds) {
    for (const int scale : options.scales) {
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
                  render.height, options.display.width, options.display.height, "step (ms)", "median", "mean", "p90");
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
