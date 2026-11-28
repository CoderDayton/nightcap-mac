// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/sgsr2.h"

#include <vk_mem_alloc.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>

#include "shaders.inc"

namespace nightcap::upscale {

using graphics::VulkanFail;

namespace {

// SGSR 2's Params block, std140.
struct Params {
  std::uint32_t render[2];
  std::uint32_t display[2];
  float render_reciprocal[2];
  float display_reciprocal[2];
  float jitter[2];
  // 1 when SceneInputs::opaque is set, for the reactive mask.
  float has_opaque;
  float padding;
  float clip_to_previous[16];
  float pre_exposure;
  float tan_half_fov_x;
  float near;
  float min_lerp;
  std::uint32_t same_camera;
  std::uint32_t reset;
  // Last frame's jitter, as `jitter`.
  float previous_jitter[2];
};
static_assert(sizeof(Params) == 144);

// More than the frames the queue can have in flight, so a slot's
// descriptors and parameters are never rewritten while the GPU reads them.
constexpr std::size_t kSlots = 8;
constexpr VkDeviceSize kSlotBytes = 256;
constexpr std::uint32_t kGroup = 8;
// History kept where the motion is zero and the colour leaves the
// neighbourhood box; SGSR 2's sample uses this for a still camera.
constexpr float kStillLerp = 0.3F;

std::uint32_t Groups(std::uint32_t size) {
  return (size + kGroup - 1) / kGroup;
}

Result<VkShaderModule> Module(VkDevice device,
                              std::span<const std::uint32_t> words) {
  VkShaderModuleCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  info.codeSize = words.size_bytes();
  info.pCode = words.data();
  VkShaderModule module = VK_NULL_HANDLE;
  if (const VkResult result =
          vkCreateShaderModule(device, &info, nullptr, &module);
      result != VK_SUCCESS) {
    return VulkanFail("vkCreateShaderModule", result);
  }
  return module;
}

Result<VkPipeline>
Compute(VkDevice device, VkPipelineLayout layout,
        std::span<const std::uint32_t> words,
        const VkSpecializationInfo *specialization = nullptr) {
  NIGHTCAP_TRY(module, Module(device, words));
  VkComputePipelineCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
  info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  info.stage.module = module;
  info.stage.pName = "main";
  info.stage.pSpecializationInfo = specialization;
  info.layout = layout;
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult result = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1,
                                                   &info, nullptr, &pipeline);
  vkDestroyShaderModule(device, module, nullptr);
  if (result != VK_SUCCESS)
    return VulkanFail("vkCreateComputePipelines", result);
  return pipeline;
}

struct Binding {
  std::uint32_t binding;
  VkDescriptorType type;
};

Result<VkDescriptorSetLayout> SetLayout(VkDevice device,
                                        std::span<const Binding> bindings,
                                        VkShaderStageFlags stages) {
  std::vector<VkDescriptorSetLayoutBinding> out;
  for (const Binding &binding : bindings) {
    VkDescriptorSetLayoutBinding one{};
    one.binding = binding.binding;
    one.descriptorType = binding.type;
    one.descriptorCount = 1;
    one.stageFlags = stages;
    out.push_back(one);
  }
  VkDescriptorSetLayoutCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  info.bindingCount = static_cast<std::uint32_t>(out.size());
  info.pBindings = out.data();
  VkDescriptorSetLayout layout = VK_NULL_HANDLE;
  if (const VkResult result =
          vkCreateDescriptorSetLayout(device, &info, nullptr, &layout);
      result != VK_SUCCESS) {
    return VulkanFail("vkCreateDescriptorSetLayout", result);
  }
  return layout;
}

Result<VkPipelineLayout> PipelineLayout(VkDevice device,
                                        VkDescriptorSetLayout set,
                                        std::uint32_t push_bytes,
                                        VkShaderStageFlags push_stages) {
  VkPushConstantRange push{push_stages, 0, push_bytes};
  VkPipelineLayoutCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  info.setLayoutCount = 1;
  info.pSetLayouts = &set;
  info.pushConstantRangeCount = push_bytes != 0 ? 1 : 0;
  info.pPushConstantRanges = &push;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  if (const VkResult result =
          vkCreatePipelineLayout(device, &info, nullptr, &layout);
      result != VK_SUCCESS) {
    return VulkanFail("vkCreatePipelineLayout", result);
  }
  return layout;
}

Result<VkSampler> Sampler(VkDevice device, VkFilter filter) {
  VkSamplerCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  info.magFilter = filter;
  info.minFilter = filter;
  info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  VkSampler sampler = VK_NULL_HANDLE;
  if (const VkResult result = vkCreateSampler(device, &info, nullptr, &sampler);
      result != VK_SUCCESS) {
    return VulkanFail("vkCreateSampler", result);
  }
  return sampler;
}

void Barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from,
             VkPipelineStageFlags2 to) {
  VkMemoryBarrier2 barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
  barrier.srcStageMask = from;
  barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
  barrier.dstStageMask = to;
  barrier.dstAccessMask =
      VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
  VkDependencyInfo dependency{};
  dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dependency.memoryBarrierCount = 1;
  dependency.pMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(commands, &dependency);
}

// Every image this class owns stays in GENERAL, read and written alike.
void ToGeneral(VkCommandBuffer commands, std::span<const VkImage> images) {
  std::vector<VkImageMemoryBarrier2> barriers;
  for (const VkImage image : images) {
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask =
        VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barriers.push_back(barrier);
  }
  VkDependencyInfo dependency{};
  dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
  dependency.imageMemoryBarrierCount =
      static_cast<std::uint32_t>(barriers.size());
  dependency.pImageMemoryBarriers = barriers.data();
  vkCmdPipelineBarrier2(commands, &dependency);
}

class Writes {
public:
  Writes &Buffer(VkDescriptorSet set, std::uint32_t binding, VkBuffer buffer,
                 VkDeviceSize offset, VkDeviceSize size,
                 VkDescriptorType type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) {
    VkDescriptorBufferInfo &info = buffer_infos_.at(buffer_count_++);
    info = {buffer, offset, size};
    Add(set, binding, type).pBufferInfo = &info;
    return *this;
  }
  Writes &Sampled(VkDescriptorSet set, std::uint32_t binding, VkSampler sampler,
                  VkImageView view, VkImageLayout layout) {
    return Image(set, binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                 {sampler, view, layout});
  }
  Writes &Storage(VkDescriptorSet set, std::uint32_t binding,
                  VkImageView view) {
    return Image(set, binding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                 {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL});
  }
  void Send(VkDevice device) {
    vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes_.size()),
                           writes_.data(), 0, nullptr);
  }

private:
  Writes &Image(VkDescriptorSet set, std::uint32_t binding,
                VkDescriptorType type, VkDescriptorImageInfo value) {
    VkDescriptorImageInfo &info = image_infos_.at(image_count_++);
    info = value;
    Add(set, binding, type).pImageInfo = &info;
    return *this;
  }
  VkWriteDescriptorSet &Add(VkDescriptorSet set, std::uint32_t binding,
                            VkDescriptorType type) {
    VkWriteDescriptorSet &write = writes_.emplace_back();
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = binding;
    write.descriptorCount = 1;
    write.descriptorType = type;
    return write;
  }

  // The writes point into these arrays; a frame writes 18 images.
  std::array<VkDescriptorBufferInfo, 4> buffer_infos_{};
  std::array<VkDescriptorImageInfo, 24> image_infos_{};
  std::size_t buffer_count_ = 0;
  std::size_t image_count_ = 0;
  std::vector<VkWriteDescriptorSet> writes_;
};

constexpr Binding kDepthBindings[] = {
    {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE}};
constexpr Binding kPassBindings[] = {
    {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER},
    {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
    {5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
    {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},
    {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {8, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
    {9, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER},
    {10, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER}};

// SGSR 2's Measured block: still then moving pixels, each a count and two
// sums of luma error in 1/256; then reactive pixels, all pixels, and pixels
// whose history was dropped, on the camera-held motion, and dropped for colour.
constexpr std::size_t kMeasured = 11;

bool Measuring() {
  static const bool on = std::getenv("NIGHTCAP_SGSR2_MEASURE") != nullptr;
  return on;
}
constexpr Binding kBlitBindings[] = {
    {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER}};

struct DepthPush {
  std::uint32_t render[2];
};

} // namespace

Result<std::unique_ptr<Sgsr2>>
Sgsr2::Create(const graphics::VulkanDevice &device, std::mutex &queue_lock) {
  std::unique_ptr<Sgsr2> out(new Sgsr2(device, queue_lock));
  NIGHTCAP_TRY_VOID(out->Init());
  return out;
}

Result<void> Sgsr2::Init() {
  const VkDevice device = device_.device();
  NIGHTCAP_TRY(linear, Sampler(device, VK_FILTER_LINEAR));
  linear_ = linear;
  NIGHTCAP_TRY(nearest, Sampler(device, VK_FILTER_NEAREST));
  nearest_ = nearest;
  NIGHTCAP_TRY(depth_layout,
               SetLayout(device, kDepthBindings, VK_SHADER_STAGE_COMPUTE_BIT));
  depth_layout_ = depth_layout;
  NIGHTCAP_TRY(pass_layout,
               SetLayout(device, kPassBindings, VK_SHADER_STAGE_COMPUTE_BIT));
  pass_layout_ = pass_layout;
  NIGHTCAP_TRY(blit_layout,
               SetLayout(device, kBlitBindings, VK_SHADER_STAGE_FRAGMENT_BIT));
  blit_layout_ = blit_layout;
  NIGHTCAP_TRY(depth_pipeline_layout,
               PipelineLayout(device, depth_layout_, sizeof(DepthPush),
                              VK_SHADER_STAGE_COMPUTE_BIT));
  depth_pipeline_layout_ = depth_pipeline_layout;
  NIGHTCAP_TRY(pass_pipeline_layout,
               PipelineLayout(device, pass_layout_, 0, 0));
  pass_pipeline_layout_ = pass_pipeline_layout;
  NIGHTCAP_TRY(blit_pipeline_layout,
               PipelineLayout(device, blit_layout_, 0, 0));
  blit_pipeline_layout_ = blit_pipeline_layout;
  NIGHTCAP_TRY(depth_single,
               Compute(device, depth_pipeline_layout_, kDepthResolve));
  depth_single_ = depth_single;
  NIGHTCAP_TRY(depth_multisampled, Compute(device, depth_pipeline_layout_,
                                           kDepthResolveMultisampled));
  depth_multisampled_ = depth_multisampled;
  NIGHTCAP_TRY(convert, Compute(device, pass_pipeline_layout_, kSgsr2Convert));
  convert_ = convert;
  const VkBool32 measure = Measuring() ? VK_TRUE : VK_FALSE;
  const VkSpecializationMapEntry measure_entry{0, 0, sizeof measure};
  const VkSpecializationInfo specialization{1, &measure_entry, sizeof measure,
                                            &measure};
  NIGHTCAP_TRY(upscale, Compute(device, pass_pipeline_layout_, kSgsr2Upscale,
                                &specialization));
  upscale_ = upscale;
  NIGHTCAP_TRY(sa_rcas_vertex, Module(device, kSaRcasVertex));
  sa_rcas_vertex_ = sa_rcas_vertex;
  NIGHTCAP_TRY(sa_rcas_fragment, Module(device, kSaRcasFragment));
  sa_rcas_fragment_ = sa_rcas_fragment;

  VkBufferCreateInfo buffer{};
  buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  buffer.size = kSlots * kSlotBytes;
  buffer.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  VmaAllocationCreateInfo host{};
  host.usage = VMA_MEMORY_USAGE_AUTO;
  host.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
               VMA_ALLOCATION_CREATE_MAPPED_BIT;
  host.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  VmaAllocationInfo mapped{};
  if (const VkResult result =
          vmaCreateBuffer(device_.allocator(), &buffer, &host, &params_,
                          &params_memory_, &mapped);
      result != VK_SUCCESS) {
    return VulkanFail("vmaCreateBuffer", result);
  }
  params_mapped_ = mapped.pMappedData;
  buffer.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  if (const VkResult result =
          vmaCreateBuffer(device_.allocator(), &buffer, &host, &measured_,
                          &measured_memory_, &mapped);
      result != VK_SUCCESS) {
    return VulkanFail("vmaCreateBuffer", result);
  }
  measured_mapped_ = mapped.pMappedData;
  std::memset(measured_mapped_, 0, kSlots * kSlotBytes);

  const VkDescriptorPoolSize sizes[] = {
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 14},
      {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 7},
      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};
  VkDescriptorPoolCreateInfo pool{};
  pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets = 4;
  pool.poolSizeCount = 4;
  pool.pPoolSizes = sizes;
  slots_.resize(kSlots);
  for (Slot &slot : slots_) {
    if (const VkResult result =
            vkCreateDescriptorPool(device, &pool, nullptr, &slot.pool);
        result != VK_SUCCESS) {
      return VulkanFail("vkCreateDescriptorPool", result);
    }
  }
  return {};
}

Sgsr2::~Sgsr2() {
  const VkDevice device = device_.device();
  {
    const std::lock_guard guard(queue_lock_);
    vkQueueWaitIdle(device_.queue());
  }
  DestroyImages();
  FreeRetired(true);
  for (Slot &slot : slots_) {
    if (slot.pool != VK_NULL_HANDLE)
      vkDestroyDescriptorPool(device, slot.pool, nullptr);
  }
  if (params_ != VK_NULL_HANDLE)
    vmaDestroyBuffer(device_.allocator(), params_, params_memory_);
  if (measured_ != VK_NULL_HANDLE)
    vmaDestroyBuffer(device_.allocator(), measured_, measured_memory_);
  for (const Blit &blit : blits_)
    vkDestroyPipeline(device, blit.pipeline, nullptr);
  for (const VkPipeline pipeline :
       {depth_single_, depth_multisampled_, convert_, upscale_}) {
    if (pipeline != VK_NULL_HANDLE)
      vkDestroyPipeline(device, pipeline, nullptr);
  }
  for (const VkShaderModule module : {sa_rcas_vertex_, sa_rcas_fragment_}) {
    if (module != VK_NULL_HANDLE)
      vkDestroyShaderModule(device, module, nullptr);
  }
  for (const VkPipelineLayout layout :
       {depth_pipeline_layout_, pass_pipeline_layout_, blit_pipeline_layout_}) {
    if (layout != VK_NULL_HANDLE)
      vkDestroyPipelineLayout(device, layout, nullptr);
  }
  for (const VkDescriptorSetLayout layout :
       {depth_layout_, pass_layout_, blit_layout_}) {
    if (layout != VK_NULL_HANDLE)
      vkDestroyDescriptorSetLayout(device, layout, nullptr);
  }
  for (const VkSampler sampler : {linear_, nearest_}) {
    if (sampler != VK_NULL_HANDLE)
      vkDestroySampler(device, sampler, nullptr);
  }
}

Result<Sgsr2::Image> Sgsr2::MakeImage(VkExtent2D size, VkFormat format,
                                      VkImageUsageFlags usage) {
  Image out;
  VkImageCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {size.width, size.height, 1};
  info.mipLevels = 1;
  info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo allocation{};
  allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  VmaAllocationInfo made{};
  if (const VkResult result =
          vmaCreateImage(device_.allocator(), &info, &allocation, &out.image,
                         &out.memory, &made);
      result != VK_SUCCESS) {
    return VulkanFail("vmaCreateImage", result);
  }
  bytes_ += made.size;
  VkImageViewCreateInfo view{};
  view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  view.image = out.image;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = format;
  view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  if (const VkResult result =
          vkCreateImageView(device_.device(), &view, nullptr, &out.view);
      result != VK_SUCCESS) {
    Destroy(out);
    return VulkanFail("vkCreateImageView", result);
  }
  return out;
}

void Sgsr2::Destroy(Image &image) {
  if (image.view != VK_NULL_HANDLE)
    vkDestroyImageView(device_.device(), image.view, nullptr);
  if (image.image != VK_NULL_HANDLE)
    vmaDestroyImage(device_.allocator(), image.image, image.memory);
  image = {};
}

void Sgsr2::DestroyImages() {
  for (Image *image : {&depth_[0], &depth_[1], &velocity_, &motion_, &luma_[0], &luma_[1],
                       &reactive_, &history_[0], &history_[1], &output_})
    Destroy(*image);
  bytes_ = 0;
  render_ = {};
  display_ = {};
}

void Sgsr2::FreeRetired(bool all) {
  std::erase_if(retired_, [&](Retired &retired) {
    if (!all && frame_ < retired.frame + kSlots)
      return false;
    for (Image &image : retired.images)
      Destroy(image);
    return true;
  });
}

Result<void> Sgsr2::Resize(VkCommandBuffer commands, VkExtent2D render,
                           VkExtent2D display) {
  // Buffers recorded earlier, submitted or not yet, may still read these.
  Retired retired{{}, frame_};
  for (Image *image : {&depth_[0], &depth_[1], &velocity_, &motion_, &luma_[0], &luma_[1],
                       &reactive_, &history_[0], &history_[1], &output_}) {
    if (image->image != VK_NULL_HANDLE)
      retired.images.push_back(std::exchange(*image, {}));
  }
  if (!retired.images.empty())
    retired_.push_back(std::move(retired));
  bytes_ = 0;
  render_ = {};
  display_ = {};
  history_valid_ = false;
  constexpr VkImageUsageFlags kReadWrite =
      VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  for (Image &depth : depth_) {
    NIGHTCAP_TRY(made, MakeImage(render, VK_FORMAT_R32_SFLOAT, kReadWrite));
    depth = made;
  }
  NIGHTCAP_TRY(velocity, MakeImage(render, VK_FORMAT_R8_UNORM,
                                   VK_IMAGE_USAGE_SAMPLED_BIT |
                                       VK_IMAGE_USAGE_TRANSFER_DST_BIT));
  velocity_ = velocity;
  NIGHTCAP_TRY(motion,
               MakeImage(render, VK_FORMAT_R16G16B16A16_SFLOAT, kReadWrite));
  motion_ = motion;
  for (Image &luma : luma_) {
    NIGHTCAP_TRY(made, MakeImage(render, VK_FORMAT_R32_UINT, kReadWrite));
    luma = made;
  }
  // The reactive mask and the previous-depth check's mismatch.
  NIGHTCAP_TRY(reactive, MakeImage(render, VK_FORMAT_R16G16B16A16_SFLOAT, kReadWrite));
  reactive_ = reactive;
  for (Image &history : history_) {
    NIGHTCAP_TRY(made, MakeImage(display, VK_FORMAT_R16G16B16A16_SFLOAT,
                                 kReadWrite | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    history = made;
  }
  NIGHTCAP_TRY(output,
               MakeImage(display, VK_FORMAT_R16G16B16A16_SFLOAT, kReadWrite));
  output_ = output;
  render_ = render;
  display_ = display;
  history_valid_ = false;

  const VkImage images[] = {depth_[0].image, depth_[1].image,   velocity_.image,   motion_.image,
                            luma_[0].image,  luma_[1].image,
                            reactive_.image, history_[0].image, history_[1].image, output_.image};
  ToGeneral(commands, images);
  // No motion vectors from the client: a zero velocity makes SGSR 2 reproject
  // depth. History's w carries over every frame, so it must start at 0, not
  // garbage.
  const VkClearColorValue zero{};
  const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  for (const VkImage image :
       {velocity_.image, history_[0].image, history_[1].image}) {
    vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1,
                         &whole);
  }
  Barrier(commands, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);

  std::fprintf(stderr, "[upscale] SGSR 2 %ux%u -> %ux%u, %.1f MiB of images\n",
               render.width, render.height, display.width, display.height,
               static_cast<double>(bytes_) / (1024.0 * 1024.0));
  return {};
}

Result<void> Sgsr2::Record(VkCommandBuffer commands,
                           const SceneInputs &inputs) {
  if (inputs.render.width == 0 || inputs.render.height == 0 ||
      inputs.display.width == 0 || inputs.display.height == 0) {
    return fail("SGSR 2 needs a scene and a display size");
  }
  if (inputs.render.width != render_.width ||
      inputs.render.height != render_.height ||
      inputs.display.width != display_.width ||
      inputs.display.height != display_.height) {
    NIGHTCAP_TRY_VOID(Resize(commands, inputs.render, inputs.display));
  }
  const VkDevice device = device_.device();
  FreeRetired(false);
  const std::size_t slot_index = frame_++ % kSlots;
  const VkDescriptorPool pool = slots_[slot_index].pool;
  vkResetDescriptorPool(device, pool, 0);
  const VkDescriptorSetLayout layouts[] = {depth_layout_, pass_layout_,
                                           pass_layout_, blit_layout_};
  VkDescriptorSet sets[4]{};
  VkDescriptorSetAllocateInfo allocate{};
  allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocate.descriptorPool = pool;
  allocate.descriptorSetCount = 4;
  allocate.pSetLayouts = layouts;
  if (const VkResult result = vkAllocateDescriptorSets(device, &allocate, sets);
      result != VK_SUCCESS) {
    return VulkanFail("vkAllocateDescriptorSets", result);
  }
  const auto [depth_set, convert_set, upscale_set, shown_set] = sets;

  const bool reset = inputs.camera.reset || !history_valid_;
  Params params{};
  params.render[0] = render_.width;
  params.render[1] = render_.height;
  params.display[0] = display_.width;
  params.display[1] = display_.height;
  params.render_reciprocal[0] = 1.0F / static_cast<float>(render_.width);
  params.render_reciprocal[1] = 1.0F / static_cast<float>(render_.height);
  params.display_reciprocal[0] = 1.0F / static_cast<float>(display_.width);
  params.display_reciprocal[1] = 1.0F / static_cast<float>(display_.height);
  std::memcpy(params.clip_to_previous,
              inputs.camera.clip_to_previous_columns.data(),
              sizeof params.clip_to_previous);
  params.jitter[0] = inputs.camera.jitter[0];
  params.jitter[1] = inputs.camera.jitter[1];
  const bool opaque = inputs.opaque != VK_NULL_HANDLE;
  params.has_opaque = opaque ? 1.0F : 0.0F;
  params.pre_exposure = 1.0F;
  params.tan_half_fov_x = inputs.camera.tan_half_fov_x;
  params.near = 0.1F;
  // Read by the shader only to pick 9 neighbours over 5; a moving camera on
  // desktop GPUs can afford the 9, for a better upscale and history clamp.
  params.same_camera = 1;
  params.min_lerp = inputs.camera.same_camera ? kStillLerp : 0.0F;
  params.reset = reset ? 1 : 0;
  params.previous_jitter[0] = previous_jitter_[0];
  params.previous_jitter[1] = previous_jitter_[1];
  previous_jitter_ = inputs.camera.jitter;
  const VkDeviceSize offset = slot_index * kSlotBytes;
  std::memcpy(static_cast<char *>(params_mapped_) + offset, &params,
              sizeof params);
  if (Measuring())
    Measure(slot_index);

  const Image &previous = history_[history_at_];
  const Image &next = history_[history_at_ ^ 1];
  Writes writes;
  writes.Sampled(depth_set, 0, nearest_, inputs.depth, inputs.depth_layout)
      .Storage(depth_set, 1, depth_[frame_at_].view);
  writes.Buffer(convert_set, 0, params_, offset, sizeof params)
      .Sampled(convert_set, 1, nearest_, inputs.color, inputs.color_layout)
      .Sampled(convert_set, 2, nearest_, depth_[frame_at_].view, VK_IMAGE_LAYOUT_GENERAL)
      .Sampled(convert_set, 9, nearest_, depth_[frame_at_ ^ 1].view, VK_IMAGE_LAYOUT_GENERAL)
      .Sampled(convert_set, 10, nearest_, luma_[frame_at_ ^ 1].view, VK_IMAGE_LAYOUT_GENERAL)
      .Sampled(convert_set, 3, nearest_, velocity_.view,
               VK_IMAGE_LAYOUT_GENERAL)
      .Storage(convert_set, 4, motion_.view)
      .Storage(convert_set, 5, luma_[frame_at_].view)
      // Without a solid-only image the shader reads none; the scene stands in.
      .Sampled(convert_set, 7, nearest_, opaque ? inputs.opaque : inputs.color,
               opaque ? inputs.opaque_layout : inputs.color_layout)
      .Storage(convert_set, 8, reactive_.view);
  writes.Buffer(upscale_set, 0, params_, offset, sizeof params)
      .Sampled(upscale_set, 1, linear_, previous.view, VK_IMAGE_LAYOUT_GENERAL)
      .Sampled(upscale_set, 2, linear_, motion_.view, VK_IMAGE_LAYOUT_GENERAL)
      .Sampled(upscale_set, 3, nearest_, luma_[frame_at_].view, VK_IMAGE_LAYOUT_GENERAL)
      .Storage(upscale_set, 4, output_.view)
      .Storage(upscale_set, 5, next.view)
      .Buffer(upscale_set, 6, measured_, offset,
              kMeasured * sizeof(std::uint32_t),
              VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
      .Sampled(upscale_set, 7, linear_, reactive_.view, VK_IMAGE_LAYOUT_GENERAL)
      .Sampled(shown_set, 0, linear_, output_.view, VK_IMAGE_LAYOUT_GENERAL);
  writes.Send(device);

  // The previous frame's draw read the output and history this frame writes.
  Barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
  const DepthPush push{{render_.width, render_.height}};
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE,
                    inputs.depth_samples > 1 ? depth_multisampled_
                                             : depth_single_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE,
                          depth_pipeline_layout_, 0, 1, &depth_set, 0, nullptr);
  vkCmdPushConstants(commands, depth_pipeline_layout_,
                     VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
  vkCmdDispatch(commands, Groups(render_.width), Groups(render_.height), 1);
  Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);

  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, convert_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE,
                          pass_pipeline_layout_, 0, 1, &convert_set, 0,
                          nullptr);
  vkCmdDispatch(commands, Groups(render_.width), Groups(render_.height), 1);
  Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);

  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, upscale_);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE,
                          pass_pipeline_layout_, 0, 1, &upscale_set, 0,
                          nullptr);
  vkCmdDispatch(commands, Groups(display_.width), Groups(display_.height), 1);
  Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);

  history_at_ ^= 1;
  frame_at_ ^= 1;
  history_valid_ = true;
  shown_set_ = shown_set;
  return {};
}

// The slot's sums are from kSlots frames ago, which the GPU has finished.
void Sgsr2::Measure(std::size_t slot) {
  auto *const sums = reinterpret_cast<std::uint32_t *>(
      static_cast<char *>(measured_mapped_) + slot * kSlotBytes);
  for (std::size_t i = 0; i < kMeasured; ++i)
    measured_sums_[i] += sums[i];
  std::memset(sums, 0, kMeasured * sizeof(std::uint32_t));
  if (frame_ % 240 != 0)
    return;
  const auto &s = measured_sums_;
  const auto error = [](std::uint64_t sum, std::uint64_t count) {
    return count == 0
               ? 0.0
               : static_cast<double>(sum) / static_cast<double>(count) / 256.0;
  };
  const std::uint64_t all = s[0] + s[3];
  std::fprintf(stderr,
               "[upscale] SGSR 2 history vs this frame, mean luma error: "
               "moving pixels (%.0f%%) %.4f with motion "
               "vectors, %.4f without; still pixels %.4f with, %.4f without\n",
               all == 0 ? 0.0
                        : 100.0 * static_cast<double>(s[3]) /
                              static_cast<double>(all),
               error(s[4], s[3]), error(s[5], s[3]), error(s[1], s[0]),
               error(s[2], s[0]));
  const auto share = [&s](std::uint64_t count) {
    return s[7] == 0 ? 0.0 : 100.0 * static_cast<double>(count) / static_cast<double>(s[7]);
  };
  std::fprintf(stderr,
               "[upscale] SGSR 2 reactive mask: %.2f%% of pixels; history dropped: %.2f%% (for colour %.2f%%); "
               "camera-held motion: %.2f%%\n",
               share(s[6]), share(s[8]), share(s[10]), share(s[9]));
  measured_sums_ = {};
}

Result<VkPipeline> Sgsr2::BlitFor(const DrawTarget &target) {
  for (const Blit &made : blits_) {
    if (made.target == target)
      return made.pipeline;
  }
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = sa_rcas_vertex_;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = sa_rcas_fragment_;
  stages[1].pName = "main";
  const VkSpecializationMapEntry sharpness_entry{0, 0, sizeof target.sharpness};
  const VkSpecializationInfo specialization{
      1, &sharpness_entry, sizeof target.sharpness, &target.sharpness};
  stages[1].pSpecializationInfo = &specialization;
  VkPipelineVertexInputStateCreateInfo vertex_input{};
  vertex_input.sType =
      VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo assembly{};
  assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{};
  viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{};
  raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode = VK_POLYGON_MODE_FILL;
  raster.cullMode = VK_CULL_MODE_NONE;
  raster.lineWidth = 1.0F;
  VkPipelineMultisampleStateCreateInfo multisample{};
  multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  multisample.rasterizationSamples = target.samples;
  VkPipelineDepthStencilStateCreateInfo depth{};
  depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  // Only the first colour target is written, as by the client's upscale.
  std::array<VkPipelineColorBlendAttachmentState, 8> blend{};
  blend[0].colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
                            VK_COLOR_COMPONENT_G_BIT |
                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo blending{};
  blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  blending.attachmentCount = target.color_count;
  blending.pAttachments = blend.data();
  const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT,
                                           VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};
  dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = dynamic_states;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = target.color_count;
  rendering.pColorAttachmentFormats = target.colors.data();
  rendering.depthAttachmentFormat = target.depth;
  rendering.stencilAttachmentFormat = target.stencil;
  VkGraphicsPipelineCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  info.pNext = &rendering;
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vertex_input;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &multisample;
  info.pDepthStencilState = &depth;
  info.pColorBlendState = &blending;
  info.pDynamicState = &dynamic;
  info.layout = blit_pipeline_layout_;
  VkPipeline pipeline = VK_NULL_HANDLE;
  if (const VkResult result = vkCreateGraphicsPipelines(
          device_.device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
      result != VK_SUCCESS) {
    return VulkanFail("vkCreateGraphicsPipelines", result);
  }
  blits_.push_back({target, pipeline});
  return pipeline;
}

Result<void> Sgsr2::Draw(VkCommandBuffer commands, const DrawTarget &target,
                         const VkViewport &viewport, const VkRect2D &scissor) {
  if (!history_valid_)
    return fail("SGSR 2 has nothing to draw yet");
  if (target.color_count == 0)
    return fail("SGSR 2 draws into a colour target");
  NIGHTCAP_TRY(pipeline, BlitFor(target));
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          blit_pipeline_layout_, 0, 1, &shown_set_, 0, nullptr);
  const VkViewport flipped{viewport.x,     viewport.y + viewport.height,
                           viewport.width, -viewport.height,
                           0.0F,           1.0F};
  vkCmdSetViewport(commands, 0, 1, &flipped);
  vkCmdSetScissor(commands, 0, 1, &scissor);
  vkCmdDraw(commands, 3, 1, 0, 0);
  return {};
}

} // namespace nightcap::upscale
