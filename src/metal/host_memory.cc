// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "host_memory.h"

#include <sys/mman.h>
#include <unistd.h>

#include <bit>
#include <cstdio>

namespace nightcap::metal {
namespace {

using graphics::VulkanFail;

constexpr VkExternalMemoryHandleTypeFlagBits kHostAllocation = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;

std::uint64_t PageAlignment(const graphics::VulkanDevice& vulkan) {
    const std::uint64_t page = static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
    const std::uint64_t wanted = vulkan.host_import_alignment();
    // mmap aligns to a page; a driver that wants more is not used.
    return wanted != 0 && std::has_single_bit(wanted) && wanted <= page ? page : 0;
}

}  // namespace

Result<HostPages> MapHostPages(const graphics::VulkanDevice& vulkan, std::uint64_t length) {
    const std::uint64_t page = PageAlignment(vulkan);
    if (page == 0) return fail("the driver cannot import host memory");
    const std::uint64_t size = (length + page - 1) / page * page;
    void* pointer = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (pointer == MAP_FAILED) return fail("mmap of " + std::to_string(size) + " bytes failed");
    // With transparent huge pages on, one written byte would cost 2 MiB.
    madvise(pointer, size, MADV_NOHUGEPAGE);
    return HostPages{pointer, size};
}

void UnmapHostPages(HostPages pages) {
    if (pages.pointer != nullptr) munmap(pages.pointer, pages.size);
}

Result<HostImport> ImportHostPages(const graphics::VulkanDevice& vulkan, HostPages pages) {
    const VkDevice device = vulkan.device();
    VkExternalMemoryBufferCreateInfo external{};
    external.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO;
    external.handleTypes = kHostAllocation;
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.pNext = &external;
    info.size = pages.size;
    info.usage = kBufferUsage;
    HostImport out;
    if (const VkResult result = vkCreateBuffer(device, &info, nullptr, &out.buffer); result != VK_SUCCESS) {
        return VulkanFail("vkCreateBuffer", result);
    }
    const auto failed = [&](const char* call, VkResult result) {
        ReleaseHostImport(vulkan, out);
        return VulkanFail(call, result);
    };
    VkMemoryRequirements needs{};
    vkGetBufferMemoryRequirements(device, out.buffer, &needs);
    VkMemoryHostPointerPropertiesEXT host{};
    host.sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT;
    if (const VkResult result = vulkan.host_pointer_properties()(device, kHostAllocation, pages.pointer, &host);
        result != VK_SUCCESS) {
        return failed("vkGetMemoryHostPointerPropertiesEXT", result);
    }
    // Coherent memory only: Metal's shared buffers need no flushes.
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(vulkan.physical_device(), &memory);
    constexpr VkMemoryPropertyFlags kWanted =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const std::uint32_t types = needs.memoryTypeBits & host.memoryTypeBits;
    std::uint32_t type = memory.memoryTypeCount;
    for (std::uint32_t i = 0; i < memory.memoryTypeCount && type == memory.memoryTypeCount; ++i) {
        if ((types >> i & 1) != 0 && (memory.memoryTypes[i].propertyFlags & kWanted) == kWanted) type = i;
    }
    if (type == memory.memoryTypeCount || needs.size > pages.size) {
        return failed("vkGetMemoryHostPointerPropertiesEXT", VK_ERROR_FEATURE_NOT_PRESENT);
    }
    VkImportMemoryHostPointerInfoEXT import{};
    import.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT;
    import.handleType = kHostAllocation;
    import.pHostPointer = pages.pointer;
    VkMemoryAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocate.pNext = &import;
    allocate.allocationSize = pages.size;
    allocate.memoryTypeIndex = type;
    if (const VkResult result = vkAllocateMemory(device, &allocate, nullptr, &out.memory); result != VK_SUCCESS) {
        return failed("vkAllocateMemory", result);
    }
    if (const VkResult result = vkBindBufferMemory(device, out.buffer, out.memory, 0); result != VK_SUCCESS) {
        return failed("vkBindBufferMemory", result);
    }
    return out;
}

void ReleaseHostImport(const graphics::VulkanDevice& vulkan, HostImport import) {
    if (import.buffer != VK_NULL_HANDLE) vkDestroyBuffer(vulkan.device(), import.buffer, nullptr);
    if (import.memory != VK_NULL_HANDLE) vkFreeMemory(vulkan.device(), import.memory, nullptr);
}

bool CanImportHostPages(const graphics::VulkanDevice& vulkan) {
    auto pages = MapHostPages(vulkan, 1);
    if (!pages) return false;
    auto import = ImportHostPages(vulkan, *pages);
    if (import) ReleaseHostImport(vulkan, *import);
    UnmapHostPages(*pages);
    if (!import)
        std::fprintf(stderr, "  [metal] large buffers stay in Vulkan memory: %s\n", import.error().message.c_str());
    return import.has_value();
}

}
