// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_VULKAN_DEVICE_H_
#define NIGHTCAP_GRAPHICS_VULKAN_DEVICE_H_

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

struct VmaAllocator_T;

namespace nightcap::graphics {

// What device selection looks at, so it can be tested without a GPU.
struct DeviceCandidate {
  std::string name;
  VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
  std::uint32_t api_version = 0;
  // Dynamic rendering, synchronization2, a graphics queue and the swapchain
  // extension.
  bool usable = false;
};

// The usable candidate to render on: the one named by `wanted` (a
// case-sensitive substring of its name) if any, else discrete before
// integrated before virtual before CPU. Earlier wins a tie.
std::optional<std::size_t> PickDevice(std::span<const DeviceCandidate> candidates, std::string_view wanted = {});

// Lets another API create the instance and device, as OpenXR must when it
// shares them. An unset hook keeps Nightcap's own call. When hooked creation
// fails, the hooks are dropped and Nightcap creates its own device.
struct VulkanCreateHooks {
  std::function<VkResult(const VkInstanceCreateInfo&, VkInstance*)> create_instance;
  std::function<VkPhysicalDevice(VkInstance)> pick_device;
  std::function<VkResult(VkPhysicalDevice, const VkDeviceCreateInfo&, VkDevice*)> create_device;
};
void SetVulkanCreateHooks(VulkanCreateHooks hooks);

// One Vulkan 1.3 instance and logical device with a single graphics queue.
// SDL's video subsystem must be up: SDL names the instance extensions its
// windows need. `NIGHTCAP_VULKAN_DEVICE` picks a device by name.
class VulkanDevice final {
 public:
  static Result<std::unique_ptr<VulkanDevice>> Create();
  ~VulkanDevice();

  VulkanDevice(const VulkanDevice&) = delete;
  VulkanDevice& operator=(const VulkanDevice&) = delete;

  VkInstance instance() const { return instance_; }
  VkPhysicalDevice physical_device() const { return physical_device_; }
  VkDevice device() const { return device_; }
  // Not internally synchronized: submit and present from one thread at a time.
  VkQueue queue() const { return queue_; }
  std::uint32_t queue_family() const { return queue_family_; }
  // Every buffer and image takes its memory from here (vk_mem_alloc.h).
  VmaAllocator_T* allocator() const { return allocator_; }
  const std::string& name() const { return name_; }
  bool fifo_latest_ready() const { return fifo_latest_ready_; }
  // VK_EXT_external_memory_host: memory the CPU allocated, used by the GPU in
  // place. Null, and an alignment of 0, without it.
  PFN_vkGetMemoryHostPointerPropertiesEXT host_pointer_properties() const { return host_pointer_properties_; }
  std::uint64_t host_import_alignment() const { return host_import_alignment_; }
  // The optional features that were enabled: those the GPU has of the ones
  // Metal's translation can use.
  const VkPhysicalDeviceFeatures& features() const { return features_; }

 private:
  VulkanDevice() = default;
  static Result<std::unique_ptr<VulkanDevice>> CreateWith(const VulkanCreateHooks& hooks);

  VkInstance instance_ = VK_NULL_HANDLE;
  VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  VmaAllocator_T* allocator_ = nullptr;
  std::uint32_t queue_family_ = 0;
  std::string name_;
  bool sdl_loaded_ = false;
  bool fifo_latest_ready_ = false;
  PFN_vkGetMemoryHostPointerPropertiesEXT host_pointer_properties_ = nullptr;
  std::uint64_t host_import_alignment_ = 0;
  VkPhysicalDeviceFeatures features_{};
};

// "VK_ERROR_DEVICE_LOST" for the results this module reports, else the number.
std::string VulkanResultName(VkResult result);

std::unexpected<Error> VulkanFail(const char* call, VkResult result);

}

#endif
