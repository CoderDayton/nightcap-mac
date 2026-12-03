// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/vulkan_device.h"

#include <SDL3/SDL_error.h>
#include <dlfcn.h>
#include <SDL3/SDL_vulkan.h>
#include <vk_mem_alloc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace nightcap::graphics {
namespace {

VulkanCreateHooks& Hooks() {
  static VulkanCreateHooks hooks;
  return hooks;
}

void PinNvidiaDriver() {
  static bool pinned = false;
  if (pinned) return;
  if (dlopen("libGLX_nvidia.so.0", RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE) == nullptr) return;
  pinned = true;
  std::fputs("  [vulkan] NVIDIA driver kept loaded for the process\n", stderr);
}

// Vulkan 1.3, spelled out because the header's macros use C casts.
constexpr std::uint32_t kApiVersion = (1U << 22) | (3U << 12);

std::string VersionText(std::uint32_t version) {
  return std::to_string((version >> 22) & 0x7FU) + "." + std::to_string((version >> 12) & 0x3FFU);
}

int TypeRank(VkPhysicalDeviceType type) {
  switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return 3;
    default: return 4;
  }
}

std::optional<std::uint32_t> GraphicsQueueFamily(VkPhysicalDevice device) {
  std::uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
  for (std::uint32_t i = 0; i < count; ++i) {
    if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) return i;
  }
  return std::nullopt;
}

bool HasExtension(VkPhysicalDevice device, const char* name) {
  std::uint32_t count = 0;
  if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr) != VK_SUCCESS) return false;
  std::vector<VkExtensionProperties> extensions(count);
  if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data()) != VK_SUCCESS) return false;
  for (const VkExtensionProperties& extension : extensions) {
    if (std::strcmp(extension.extensionName, name) == 0) return true;
  }
  return false;
}

DeviceCandidate Describe(VkPhysicalDevice device) {
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(device, &properties);
  DeviceCandidate candidate;
  candidate.name = properties.deviceName;
  candidate.type = properties.deviceType;
  candidate.api_version = properties.apiVersion;
  if (properties.apiVersion < kApiVersion) return candidate;

  VkPhysicalDeviceVulkan13Features features13{};
  features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
  VkPhysicalDeviceFeatures2 features{};
  features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
  features.pNext = &features13;
  vkGetPhysicalDeviceFeatures2(device, &features);
  // All four are required of any Vulkan 1.3 driver.
  candidate.usable = features13.dynamicRendering == VK_TRUE && features13.synchronization2 == VK_TRUE &&
                     features13.maintenance4 == VK_TRUE && features13.shaderDemoteToHelperInvocation == VK_TRUE &&
                     GraphicsQueueFamily(device).has_value() && HasExtension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
  return candidate;
}

}  // namespace

std::string VulkanResultName(VkResult result) {
  switch (result) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    default: return "VkResult " + std::to_string(static_cast<int>(result));
  }
}

std::unexpected<Error> VulkanFail(const char* call, VkResult result) {
  return fail(std::string(call) + " failed: " + VulkanResultName(result));
}

void SetVulkanCreateHooks(VulkanCreateHooks hooks) { Hooks() = std::move(hooks); }

std::optional<std::size_t> PickDevice(std::span<const DeviceCandidate> candidates, std::string_view wanted) {
  std::optional<std::size_t> best;
  for (std::size_t i = 0; i < candidates.size(); ++i) {
    const DeviceCandidate& candidate = candidates[i];
    if (!candidate.usable) continue;
    if (!wanted.empty() && candidate.name.find(wanted) != std::string::npos) return i;
    if (!best || TypeRank(candidate.type) < TypeRank(candidates[*best].type)) best = i;
  }
  return best;
}

Result<std::unique_ptr<VulkanDevice>> VulkanDevice::Create() {
  const VulkanCreateHooks& hooks = Hooks();
  if (hooks.create_instance || hooks.pick_device || hooks.create_device) {
    Result<std::unique_ptr<VulkanDevice>> hooked = CreateWith(hooks);
    if (hooked) return hooked;
    std::fprintf(stderr, "  [vulkan] the OpenXR device failed (%s); using Nightcap's own\n",
                 hooked.error().message.c_str());
    Hooks() = {};
  }
  return CreateWith({});
}

Result<std::unique_ptr<VulkanDevice>> VulkanDevice::CreateWith(const VulkanCreateHooks& hooks) {
  std::unique_ptr<VulkanDevice> out(new VulkanDevice());

  if (!SDL_Vulkan_LoadLibrary(nullptr)) return fail(std::string("SDL_Vulkan_LoadLibrary failed: ") + SDL_GetError());
  out->sdl_loaded_ = true;
  Uint32 extension_count = 0;
  const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&extension_count);
  if (extensions == nullptr) return fail(std::string("SDL_Vulkan_GetInstanceExtensions failed: ") + SDL_GetError());

  VkApplicationInfo application{};
  application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  application.pApplicationName = "Nightcap";
  application.apiVersion = kApiVersion;
  VkInstanceCreateInfo instance_info{};
  instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  instance_info.pApplicationInfo = &application;
  instance_info.enabledExtensionCount = extension_count;
  instance_info.ppEnabledExtensionNames = extensions;
  const VkResult instance_result = hooks.create_instance ? hooks.create_instance(instance_info, &out->instance_)
                                                         : vkCreateInstance(&instance_info, nullptr, &out->instance_);
  if (const VkResult result = instance_result; result != VK_SUCCESS) {
    return VulkanFail("vkCreateInstance", result);
  }
  PinNvidiaDriver();

  std::uint32_t device_count = 0;
  if (const VkResult result = vkEnumeratePhysicalDevices(out->instance_, &device_count, nullptr);
      result != VK_SUCCESS) {
    return VulkanFail("vkEnumeratePhysicalDevices", result);
  }
  std::vector<VkPhysicalDevice> devices(device_count);
  if (const VkResult result = vkEnumeratePhysicalDevices(out->instance_, &device_count, devices.data());
      result != VK_SUCCESS && result != VK_INCOMPLETE) {
    return VulkanFail("vkEnumeratePhysicalDevices", result);
  }
  devices.resize(device_count);
  std::vector<DeviceCandidate> candidates;
  candidates.reserve(devices.size());
  for (const VkPhysicalDevice device : devices) candidates.push_back(Describe(device));

  const char* wanted = std::getenv("NIGHTCAP_VULKAN_DEVICE");
  std::optional<std::size_t> picked = PickDevice(candidates, wanted != nullptr ? wanted : "");
  if (hooks.pick_device) {
    const VkPhysicalDevice chosen = hooks.pick_device(out->instance_);
    const auto at = std::find(devices.begin(), devices.end(), chosen);
    if (at == devices.end() || !candidates[static_cast<std::size_t>(at - devices.begin())].usable) {
      return fail("the device OpenXR picked cannot run Nightcap");
    }
    const auto index = static_cast<std::size_t>(at - devices.begin());
    if (picked && *picked != index) {
      std::fprintf(stderr, "  [vulkan] using %s, the headset's GPU, not %s\n", candidates[index].name.c_str(),
                   candidates[*picked].name.c_str());
    }
    picked = index;
  }
  if (!picked) {
    std::string seen;
    for (const DeviceCandidate& candidate : candidates) {
      seen += seen.empty() ? "" : ", ";
      seen += candidate.name + " (Vulkan " + VersionText(candidate.api_version) + ")";
    }
    return fail("no Vulkan 1.3 device with dynamic rendering and a swapchain; found: " +
                (seen.empty() ? std::string("none") : seen));
  }
  out->physical_device_ = devices[*picked];
  out->name_ = candidates[*picked].name;
  out->queue_family_ = *GraphicsQueueFamily(out->physical_device_);

  const float priority = 1.0F;
  VkDeviceQueueCreateInfo queue_info{};
  queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  queue_info.queueFamilyIndex = out->queue_family_;
  queue_info.queueCount = 1;
  queue_info.pQueuePriorities = &priority;
  VkPhysicalDeviceVulkan13Features features13{};
  features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
  features13.dynamicRendering = VK_TRUE;
  features13.synchronization2 = VK_TRUE;
  // Translated Metal shaders size compute threadgroups by constant id and
  // discard fragments by demoting them.
  features13.maintenance4 = VK_TRUE;
  features13.shaderDemoteToHelperInvocation = VK_TRUE;
  // One timeline per Metal queue tracks its buffers: fences cost 0.2-14 ms each to create on NVIDIA.
  VkPhysicalDeviceVulkan12Features features12{};
  features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
  features12.timelineSemaphore = VK_TRUE;
  features13.pNext = &features12;
  VkPhysicalDeviceFeatures supported{};
  vkGetPhysicalDeviceFeatures(out->physical_device_, &supported);
  out->features_.shaderStorageImageWriteWithoutFormat = supported.shaderStorageImageWriteWithoutFormat;
  out->features_.shaderStorageImageReadWithoutFormat = supported.shaderStorageImageReadWithoutFormat;
  // FSR 3.1 writes r8, r16f and rg16f storage images.
  out->features_.shaderStorageImageExtendedFormats = supported.shaderStorageImageExtendedFormats;
  out->features_.depthClamp = supported.depthClamp;
  out->features_.depthBiasClamp = supported.depthBiasClamp;
  out->features_.fillModeNonSolid = supported.fillModeNonSolid;
  out->features_.samplerAnisotropy = supported.samplerAnisotropy;
  out->features_.independentBlend = supported.independentBlend;
  out->features_.textureCompressionBC = supported.textureCompressionBC;
  std::vector<const char*> device_extensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  // A swapchain may use this present mode only with its feature enabled.
  VkPhysicalDevicePresentModeFifoLatestReadyFeaturesKHR latest_ready{};
  latest_ready.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_MODE_FIFO_LATEST_READY_FEATURES_KHR;
  latest_ready.presentModeFifoLatestReady = VK_TRUE;
  for (const char* name :
       {VK_KHR_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME, VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME}) {
    if (!HasExtension(out->physical_device_, name)) continue;
    device_extensions.push_back(name);
    latest_ready.pNext = features13.pNext;
    features13.pNext = &latest_ready;
    out->fifo_latest_ready_ = true;
    break;
  }
  // Mesa 26.3 RADV only initializes device->ps_epilogs when an EDS3-class
  // feature is enabled, even though Vulkan 1.3 pipelines can still trigger a
  // dynamic PS epilog lookup at draw time and crash on a null ops pointer.
  VkPhysicalDeviceExtendedDynamicState3FeaturesEXT eds3{};
  eds3.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT;
  if (HasExtension(out->physical_device_, VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME)) {
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT supported_eds3{};
    supported_eds3.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT;
    VkPhysicalDeviceFeatures2 supported_features2{};
    supported_features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    supported_features2.pNext = &supported_eds3;
    vkGetPhysicalDeviceFeatures2(out->physical_device_, &supported_features2);
    if (supported_eds3.extendedDynamicState3ColorWriteMask == VK_TRUE) {
      eds3.extendedDynamicState3ColorWriteMask = VK_TRUE;
      eds3.pNext = features13.pNext;
      features13.pNext = &eds3;
      device_extensions.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
    }
  }
  const bool host_import = HasExtension(out->physical_device_, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
  if (host_import) device_extensions.push_back(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
  VkDeviceCreateInfo device_info{};
  device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  device_info.pNext = &features13;
  device_info.pEnabledFeatures = &out->features_;
  device_info.queueCreateInfoCount = 1;
  device_info.pQueueCreateInfos = &queue_info;
  device_info.enabledExtensionCount = static_cast<std::uint32_t>(device_extensions.size());
  device_info.ppEnabledExtensionNames = device_extensions.data();
  const VkResult device_result = hooks.create_device
                                     ? hooks.create_device(out->physical_device_, device_info, &out->device_)
                                     : vkCreateDevice(out->physical_device_, &device_info, nullptr, &out->device_);
  if (const VkResult result = device_result; result != VK_SUCCESS) {
    return VulkanFail("vkCreateDevice", result);
  }
  vkGetDeviceQueue(out->device_, out->queue_family_, 0, &out->queue_);
  if (host_import) {
    VkPhysicalDeviceExternalMemoryHostPropertiesEXT host{};
    host.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &host;
    vkGetPhysicalDeviceProperties2(out->physical_device_, &properties);
    out->host_pointer_properties_ = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(
        vkGetDeviceProcAddr(out->device_, "vkGetMemoryHostPointerPropertiesEXT"));
    if (out->host_pointer_properties_ != nullptr) out->host_import_alignment_ = host.minImportedHostPointerAlignment;
  }

  VmaAllocatorCreateInfo allocator_info{};
  allocator_info.physicalDevice = out->physical_device_;
  allocator_info.device = out->device_;
  allocator_info.instance = out->instance_;
  allocator_info.vulkanApiVersion = kApiVersion;
  if (const VkResult result = vmaCreateAllocator(&allocator_info, &out->allocator_); result != VK_SUCCESS) {
    return VulkanFail("vmaCreateAllocator", result);
  }
  std::fprintf(stderr, "  [vulkan] device: %s\n", out->name_.c_str());
  return out;
}

VulkanDevice::~VulkanDevice() {
  if (device_ != VK_NULL_HANDLE) {
    vkDeviceWaitIdle(device_);
    if (allocator_ != nullptr) vmaDestroyAllocator(allocator_);
    vkDestroyDevice(device_, nullptr);
  }
  if (instance_ != VK_NULL_HANDLE) vkDestroyInstance(instance_, nullptr);
  if (sdl_loaded_) SDL_Vulkan_UnloadLibrary();
}

}  // namespace nightcap::graphics
