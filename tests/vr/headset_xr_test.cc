// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/vr/headset.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <thread>
#include <vector>

namespace nightcap::vr {
namespace {

// Needs a running OpenXR runtime, such as
// `XRT_COMPOSITOR_NULL=1 monado-service` with XR_RUNTIME_JSON pointing at it.
bool Wanted() {
    const char* wanted = std::getenv("NIGHTCAP_TEST_XR");
    return wanted != nullptr && std::string_view(wanted) == "1";
}

struct Gpu {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t family = 0;
    std::mutex queue_lock;

    ~Gpu() {
        if (device != VK_NULL_HANDLE) vkDestroyDevice(device, nullptr);
        if (instance != VK_NULL_HANDLE) vkDestroyInstance(instance, nullptr);
    }
};

void Create(Gpu& gpu, const graphics::VulkanCreateHooks& hooks) {
    VkApplicationInfo application{};
    application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo instance{};
    instance.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance.pApplicationInfo = &application;
    ASSERT_EQ(hooks.create_instance(instance, &gpu.instance), VK_SUCCESS);
    gpu.physical = hooks.pick_device(gpu.instance);
    ASSERT_NE(gpu.physical, VK_NULL_HANDLE);
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu.physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu.physical, &count, families.data());
    for (std::uint32_t i = 0; i < count; ++i) {
        if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
            gpu.family = i;
            break;
        }
    }
    const float priority = 1;
    VkDeviceQueueCreateInfo queue{};
    queue.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue.queueFamilyIndex = gpu.family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.synchronization2 = VK_TRUE;
    VkDeviceCreateInfo device{};
    device.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device.pNext = &features13;
    device.queueCreateInfoCount = 1;
    device.pQueueCreateInfos = &queue;
    ASSERT_EQ(hooks.create_device(gpu.physical, device, &gpu.device), VK_SUCCESS);
    vkGetDeviceQueue(gpu.device, gpu.family, 0, &gpu.queue);
}

struct Eye {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
};

Eye MakeEye(const Gpu& gpu, VkExtent2D size) {
    Eye eye;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R8G8B8A8_UNORM;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    vkCreateImage(gpu.device, &info, nullptr, &eye.image);
    VkMemoryRequirements needs{};
    vkGetImageMemoryRequirements(gpu.device, eye.image, &needs);
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
    VkMemoryAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocate.allocationSize = needs.size;
    for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        if ((needs.memoryTypeBits & (1U << i)) != 0) {
            allocate.memoryTypeIndex = i;
            break;
        }
    }
    vkAllocateMemory(gpu.device, &allocate, nullptr, &eye.memory);
    vkBindImageMemory(gpu.device, eye.image, eye.memory, 0);
    return eye;
}

void ToTransferSource(VkCommandBuffer commands, VkImage image, VkImageLayout from) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = from;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &barrier);
}

TEST(VrHeadsetXrTest, RunsFramesAgainstARealRuntime) {
    if (!Wanted()) GTEST_SKIP() << "set NIGHTCAP_TEST_XR=1 with an OpenXR runtime running";
    std::string why;
    // The headset's swapchains belong to the device, so it goes first.
    Gpu gpu;
    std::unique_ptr<Headset> headset = Headset::Open({}, &why);
    ASSERT_NE(headset, nullptr) << why;
    ASSERT_NO_FATAL_FAILURE(Create(gpu, headset->VulkanHooks()));
    ASSERT_TRUE(headset->Start(gpu.instance, gpu.physical, gpu.device, gpu.family, &gpu.queue_lock, &why)) << why;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!headset->Active() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    ASSERT_TRUE(headset->Active());

    const VkExtent2D size = headset->eye_size();
    EXPECT_GT(size.width, 0U);
    Eye eyes[2] = {MakeEye(gpu, size), MakeEye(gpu, size)};
    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = gpu.family;
    VkCommandPool pool = VK_NULL_HANDLE;
    vkCreateCommandPool(gpu.device, &pool_info, nullptr, &pool);
    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = pool;
    allocate.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(gpu.device, &allocate, &commands);

    int recorded = 0;
    ClientState state;
    for (int frame = 0; frame < 120; ++frame) {
        headset->Update(state);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        vkBeginCommandBuffer(commands, &begin);
        for (const Eye& eye : eyes) {
            ToTransferSource(commands, eye.image,
                             frame == 0 ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
        const EyeImage images[2] = {
            {eyes[0].image, VK_FORMAT_R8G8B8A8_UNORM, size}, {eyes[1].image, VK_FORMAT_R8G8B8A8_UNORM, size}};
        recorded += headset->Record(commands, images) ? 1 : 0;
        vkEndCommandBuffer(commands);
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        VkResult result = VK_SUCCESS;
        {
            const std::lock_guard guard(gpu.queue_lock);
            result = vkQueueSubmit(gpu.queue, 1, &submit, VK_NULL_HANDLE);
        }
        headset->Submitted(result == VK_SUCCESS);
        vkQueueWaitIdle(gpu.queue);
        ASSERT_EQ(result, VK_SUCCESS);
    }
    EXPECT_EQ(state.valid, 1);
    EXPECT_GT(recorded, 60);
    EXPECT_GT(state.eye_fov[0][0], 0);
    EXPECT_GT(state.eye_offsets[1][0], 0);
    // The session starts centred on the player, wherever they stand in the room.
    const ClientPose& head = state.poses[static_cast<std::size_t>(PoseSlot::kHead)];
    EXPECT_NEAR(head.position[0], 0, 0.05);
    EXPECT_NEAR(head.position[2], 0, 0.05);

    vkDeviceWaitIdle(gpu.device);
    vkDestroyCommandPool(gpu.device, pool, nullptr);
    for (const Eye& eye : eyes) {
        vkDestroyImage(gpu.device, eye.image, nullptr);
        vkFreeMemory(gpu.device, eye.memory, nullptr);
    }
    headset.reset();
}

}
}
