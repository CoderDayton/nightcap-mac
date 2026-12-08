// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/vulkan_gpus.h"

#include "nightcap/graphics/host_vulkan_drivers.h"

#include <dlfcn.h>

#include <cstdio>
#include <cstring>
#include <map>

namespace nightcap::graphics {
namespace {

int TypeRank(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return 3;
    default: return 4;
    }
}

}

bool Names(const DeviceCandidate& candidate, const GpuValue& asked) {
    if (asked.name.empty()) return false;
    return asked.id.empty() ? candidate.name.find(asked.name) != std::string::npos
                            : candidate.id == asked.id && candidate.name == asked.name;
}

std::optional<std::size_t> PickDevice(std::span<const DeviceCandidate> candidates, std::string_view wanted) {
    const GpuValue asked = ParseGpuValue(wanted);
    std::optional<std::size_t> best, named, containing;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const DeviceCandidate& candidate = candidates[i];
        if (!candidate.usable) continue;
        if (!best || TypeRank(candidate.type) < TypeRank(candidates[*best].type)) best = i;
        // As in GpuChoices: a CPU renderer is never chosen by name, only as the last resort.
        if (candidate.type == VK_PHYSICAL_DEVICE_TYPE_CPU) continue;
        if (Names(candidate, asked)) {
            if (!asked.id.empty()) return i;
            if (!containing) containing = i;
        }
        if (!asked.name.empty() && !named && candidate.name == asked.name) named = i;
    }
    return named ? named : containing ? containing : best;
}

std::vector<GpuChoice> GpuChoices(std::span<const DeviceCandidate> candidates) {
    const auto offered = [](const DeviceCandidate& gpu) {
        return gpu.usable && gpu.type != VK_PHYSICAL_DEVICE_TYPE_CPU;
    };
    std::map<std::string_view, int> twins;
    for (const DeviceCandidate& gpu : candidates) {
        if (offered(gpu)) ++twins[gpu.name];
    }
    std::map<std::string_view, int> seen;
    std::vector<GpuChoice> out;
    for (const DeviceCandidate& gpu : candidates) {
        if (!offered(gpu)) continue;
        GpuChoice choice{FormatGpuValue(gpu.name, gpu.id), gpu.name};
        const int number = ++seen[gpu.name];
        if (twins[gpu.name] > 1) {
            const std::string_view pci = std::string_view(gpu.pci).starts_with("0000:")
                                             ? std::string_view(gpu.pci).substr(5)
                                             : std::string_view(gpu.pci);
            choice.label += pci.empty() ? " (" + std::to_string(number) + ")" : " (PCI " + std::string(pci) + ")";
        }
        out.push_back(std::move(choice));
    }
    return out;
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
    if (properties.apiVersion < kVulkanApiVersion) return candidate;

    VkPhysicalDevicePCIBusInfoPropertiesEXT bus{};
    bus.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PCI_BUS_INFO_PROPERTIES_EXT;
    VkPhysicalDeviceIDProperties ids{};
    ids.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
    const bool has_bus = HasExtension(device, VK_EXT_PCI_BUS_INFO_EXTENSION_NAME);
    ids.pNext = has_bus ? &bus : nullptr;
    VkPhysicalDeviceProperties2 more{};
    more.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    more.pNext = &ids;
    vkGetPhysicalDeviceProperties2(device, &more);
    char text[kGpuIdLength + 1] = {};
    for (std::size_t i = 0; i < VK_UUID_SIZE; ++i) std::snprintf(text + 2 * i, 3, "%02x", ids.deviceUUID[i]);
    candidate.id = text;
    if (has_bus) {
        char slot[16];
        std::snprintf(slot, sizeof slot, "%04x:%02x:%02x.%x", bus.pciDomain & 0xffffU, bus.pciBus & 0xffU,
                      bus.pciDevice & 0x1fU, bus.pciFunction & 0x7U);
        candidate.pci = slot;
    }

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

void PinNvidiaDriver() {
    static bool pinned = false;
    if (pinned) return;
    if (dlopen("libGLX_nvidia.so.0", RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE) == nullptr) return;
    pinned = true;
    std::fputs("  [vulkan] NVIDIA driver kept loaded for the process\n", stderr);
}

Result<std::vector<DeviceCandidate>> ListGpus() {
    PrepareHostVulkanDrivers();
    VkApplicationInfo application{};
    application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application.pApplicationName = "Nightcap";
    application.apiVersion = kVulkanApiVersion;
    VkInstanceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &application;
    VkInstance instance = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateInstance(&info, nullptr, &instance); result != VK_SUCCESS) {
        return fail("Vulkan did not start (VkResult " + std::to_string(static_cast<int>(result)) + ")");
    }
    PinNvidiaDriver();
    std::uint32_t count = 0;
    std::vector<VkPhysicalDevice> devices;
    VkResult result = vkEnumeratePhysicalDevices(instance, &count, nullptr);
    if (result == VK_SUCCESS) {
        devices.resize(count);
        result = vkEnumeratePhysicalDevices(instance, &count, devices.data());
        devices.resize(count);
    }
    std::vector<DeviceCandidate> out;
    if (result == VK_SUCCESS || result == VK_INCOMPLETE) {
        for (const VkPhysicalDevice device : devices) out.push_back(Describe(device));
    }
    vkDestroyInstance(instance, nullptr);
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return fail("Vulkan could not list the GPUs (VkResult " + std::to_string(static_cast<int>(result)) + ")");
    }
    return out;
}

}
