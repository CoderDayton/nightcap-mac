// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <gtest/gtest.h>
#include <vk_mem_alloc.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <functional>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "nightcap/graphics/overlay_compositor.h"
#include "nightcap/graphics/overlay_source.h"
#include "nightcap/graphics/surface_commits.h"
#include "nightcap/graphics/vulkan_device.h"
#include "nightcap/graphics/vulkan_swapchain.h"
#include "nightcap/graphics/dead_keys.h"
#include "nightcap/graphics/window_looks.h"
#include "nightcap/graphics/wayland_subsurfaces.h"

namespace nightcap::graphics {
namespace {

DeviceCandidate Candidate(const char* name, VkPhysicalDeviceType type, bool usable = true) {
    DeviceCandidate candidate;
    candidate.name = name;
    candidate.type = type;
    candidate.usable = usable;
    return candidate;
}

TEST(WaylandSubsurfaces, FillsAViewWithTheMiddleOfItsLastPicture) {
    using Part = PicturePart;
    EXPECT_EQ(PartToFill({800, 400}, 800, 400), (Part{0, 0, 800, 400}));
    // Points on a scaled screen: only the shape counts.
    EXPECT_EQ(PartToFill({1200, 600}, 800, 400), (Part{0, 0, 1200, 600}));
    EXPECT_EQ(PartToFill({800, 400}, 600, 400), (Part{100, 0, 600, 400}));
    EXPECT_EQ(PartToFill({800, 400}, 1600, 400), (Part{0, 100, 800, 200}));
    EXPECT_EQ(PartToFill({800, 400}, 800, 200), (Part{0, 100, 800, 200}));
}

TEST(WaylandSubsurfaces, KeepsAPanelsLastPictureAtItsOwnSize) {
    using Kept = KeptPicture;
    EXPECT_EQ(PartToKeep({800, 40}, 800, 40, 1), (Kept{{0, 0, 800, 40}, 800, 40}));
    EXPECT_EQ(PartToKeep({800, 40}, 600, 30, 1), (Kept{{0, 0, 600, 30}, 600, 30}));
    EXPECT_EQ(PartToKeep({800, 40}, 1000, 90, 1), (Kept{{0, 0, 800, 40}, 800, 40})) << "a larger view shows an edge";
    EXPECT_EQ(PartToKeep({1200, 60}, 600, 90, 1.5), (Kept{{0, 0, 900, 60}, 600, 40}));
}

TEST(LastPictureTest, AViewThatSticksOutIsCutAtTheWindowsEdge) {
    using Inside = graphics::InsidePart;
    using Kept = graphics::KeptPicture;
    EXPECT_EQ(graphics::PartInside(0, 0, 700, 528, 700, 528), std::nullopt);
    EXPECT_EQ(graphics::PartInside(0, 0, 700, 600, 700, 528), (Inside{0, 0, 700, 528}));
    EXPECT_EQ(graphics::PartInside(-20, 500, 100, 60, 700, 528), (Inside{20, 0, 80, 28}));
    EXPECT_EQ(graphics::PartInside(0, 600, 100, 60, 700, 528), (Inside{0, 0, 100, 1})) << "never an empty part";

    const Kept whole{{0, 0, 1400, 1200}, 700, 600};
    EXPECT_EQ(graphics::CutTo(whole, {0, 0, 700, 528}), (Kept{{0, 0, 1400, 1056}, 700, 528}));
    EXPECT_EQ(graphics::CutTo(whole, {20, 10, 80, 28}), (Kept{{40, 20, 160, 56}, 80, 28}));
    EXPECT_EQ(graphics::CutTo({{0, 0, 100, 50}, 100, 50}, {150, 0, 50, 90}), (Kept{{99, 0, 1, 50}, 1, 50}))
        << "a last picture smaller than its view is never read past its end";
}

TEST(WindowLooks, ATitleBarsTextReadsOnItsColor) {
    const std::string dark = TitleBarScheme(0x1f1f23), light = TitleBarScheme(0xf2d06b);
    EXPECT_NE(dark.find("\nactiveBackground=31,31,35\n"), std::string::npos) << dark;
    EXPECT_NE(dark.find("\ninactiveBackground=31,31,35\n"), std::string::npos);
    EXPECT_NE(dark.find("\nactiveForeground=252,252,252\n"), std::string::npos);
    EXPECT_NE(light.find("\nactiveBackground=242,208,107\n"), std::string::npos) << light;
    EXPECT_NE(light.find("\nactiveForeground=35,38,41\n"), std::string::npos);
}

TEST(DeadKeysTest, AreFoundInTheLayoutInUseAtEveryLevel) {
    if (dlopen("libxkbcommon.so.0", RTLD_NOW) == nullptr) GTEST_SKIP() << "no libxkbcommon";
    constexpr std::string_view kKeymap = R"(xkb_keymap {
xkb_keycodes { minimum = 8; maximum = 255; <A> = 21; <B> = 48; <C> = 30; <D> = 108; };
xkb_types { type "FOUR" { modifiers = Shift+Mod5; map[Shift] = Level2; map[Mod5] = Level3; map[Shift+Mod5] = Level4;
level_name[Level1] = "1"; level_name[Level2] = "2"; level_name[Level3] = "3"; level_name[Level4] = "4"; }; };
xkb_compatibility { };
xkb_symbols { name[Group1] = "One"; name[Group2] = "Two";
key <A> { type = "FOUR", [ equal, plus, NoSymbol, NoSymbol ], [ dead_acute, dead_grave, dead_cedilla, dead_ogonek ] };
key <B> { type = "FOUR", [ dead_circumflex, asciicircum, NoSymbol, dead_greek ], [ a, A, NoSymbol, NoSymbol ] };
key <C> { type = "FOUR", [ grave, asciitilde, AccessX_Enable, NoSymbol ], [ b, B, NoSymbol, NoSymbol ] };
key <D> { type = "FOUR", [ Alt_R, Meta_R, NoSymbol, NoSymbol ], [ Multi_key, Multi_key, NoSymbol, NoSymbol ] }; }; };
)";
    EXPECT_EQ(DeadKeysIn(kKeymap, 0), (DeadKeys{{40, {0xfe52, 0, 0, 0xfe8c}}}));
    EXPECT_EQ(DeadKeysIn(kKeymap, 1),
              (DeadKeys{{13, {0xfe51, 0xfe50, 0xfe5b, 0xfe5c}}, {100, {0xff20, 0xff20, 0, 0}}}));
    EXPECT_TRUE(DeadKeysIn("", 0).empty());
    EXPECT_TRUE(DeadKeysIn("xkb_keymap {", 0).empty());
}

TEST(PickDevice, PrefersDiscreteOverIntegratedOverCpu) {
    const std::vector<DeviceCandidate> candidates = {
        Candidate("llvmpipe", VK_PHYSICAL_DEVICE_TYPE_CPU),
        Candidate("Intel HD", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU),
        Candidate("GTX 950", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
    };
    EXPECT_EQ(PickDevice(candidates), 2U);
    EXPECT_EQ(PickDevice(std::span(candidates).first(2)), 1U);
    EXPECT_EQ(PickDevice(std::span(candidates).first(1)), 0U);
}

TEST(PickDevice, SkipsUnusableDevices) {
    const std::vector<DeviceCandidate> candidates = {
        Candidate("old discrete", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, false),
        Candidate("Intel HD", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU),
    };
    EXPECT_EQ(PickDevice(candidates), 1U);
    EXPECT_EQ(PickDevice(std::span(candidates).first(1)), std::nullopt);
    EXPECT_EQ(PickDevice({}), std::nullopt);
}

TEST(PickDevice, FirstOfEqualRankWins) {
    const std::vector<DeviceCandidate> candidates = {
        Candidate("first", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
        Candidate("second", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
    };
    EXPECT_EQ(PickDevice(candidates), 0U);
}

TEST(PickDevice, NamedDeviceWinsWhenUsable) {
    const std::vector<DeviceCandidate> candidates = {
        Candidate("GTX 950", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
        Candidate("Intel HD", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU),
        Candidate("broken Intel", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU, false),
    };
    EXPECT_EQ(PickDevice(candidates, "Intel"), 1U);
    EXPECT_EQ(PickDevice(candidates, "broken"), 0U);
    EXPECT_EQ(PickDevice(candidates, "no such device"), 0U);
}

// The GPU setting saves a full name, which may also be the start of another's.
TEST(PickDevice, AnExactNameWinsOverOneContainingIt) {
    const std::vector<DeviceCandidate> candidates = {
        Candidate("NVIDIA GeForce RTX 4090 D", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
        Candidate("NVIDIA GeForce RTX 4090", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
    };
    EXPECT_EQ(PickDevice(candidates, "NVIDIA GeForce RTX 4090"), 1U);
    EXPECT_EQ(PickDevice(candidates, "4090"), 0U);
}

constexpr std::string_view kTwin = "NVIDIA GeForce RTX 3060";
constexpr std::string_view kIdA = "0a1b2c3d4e5f60718293a4b5c6d7e8f9";
constexpr std::string_view kIdB = "ffeeddccbbaa99887766554433221100";
constexpr std::string_view kIdC = "00000000000000000000000000000abc";

DeviceCandidate WithId(DeviceCandidate candidate, std::string_view id, std::string pci = {}) {
    candidate.id = std::string(id);
    candidate.pci = std::move(pci);
    return candidate;
}

std::string Value(std::string_view name, std::string_view id) { return std::string(name) + "@" + std::string(id); }

TEST(PickDevice, NameAndIdPickOneOfTwinGpus) {
    const std::vector<DeviceCandidate> candidates = {
        WithId(Candidate(kTwin.data(), VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU), kIdA),
        WithId(Candidate(kTwin.data(), VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU), kIdB),
    };
    EXPECT_EQ(PickDevice(candidates, Value(kTwin, kIdB)), 1U);
    EXPECT_EQ(PickDevice(candidates, Value(kTwin, kIdA)), 0U);
    // A card swapped for the same model is still found by its name.
    EXPECT_EQ(PickDevice(candidates, Value(kTwin, kIdC)), 0U);
    // The id alone is not enough.
    EXPECT_EQ(PickDevice(candidates, Value("NVIDIA GeForce RTX 4090", kIdB)), 0U);
}

// A saved GPU whose model is gone falls back to automatic, not to a model whose name contains it.
TEST(PickDevice, ASavedGpuNeverPicksAnotherModelByPartOfItsName) {
    const std::vector<DeviceCandidate> candidates = {
        Candidate("Intel Arc A770", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
        WithId(Candidate("NVIDIA GeForce RTX 3060 Ti", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU), kIdB),
    };
    EXPECT_EQ(PickDevice(candidates, Value(kTwin, kIdA)), 0U);
    EXPECT_EQ(PickDevice(candidates, kTwin), 1U);
}

// Settings never offers a CPU renderer, so naming one picks as Automatic does; with nothing else it still runs.
TEST(PickDevice, ANamedCpuRendererIsPassedOverForAGpu) {
    const std::vector<DeviceCandidate> candidates = {
        Candidate("llvmpipe (LLVM 19.1.7, 256 bits)", VK_PHYSICAL_DEVICE_TYPE_CPU),
        WithId(Candidate("AMD Radeon 780M", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU), kIdC, "0000:c4:00.0"),
    };
    EXPECT_EQ(PickDevice(candidates, "llvmpipe (LLVM 19.1.7, 256 bits)"), 1U);
    EXPECT_EQ(PickDevice(candidates, "llvmpipe"), 1U);
    const std::vector<DeviceCandidate> only_cpu = {Candidate("llvmpipe", VK_PHYSICAL_DEVICE_TYPE_CPU)};
    EXPECT_EQ(PickDevice(only_cpu, "llvmpipe"), 0U);
}

TEST(GpuChoices, TwinGpusGetAnEntryEachNamedBySlot) {
    const std::vector<DeviceCandidate> candidates = {
        WithId(Candidate(kTwin.data(), VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU), kIdA, "0000:01:00.0"),
        WithId(Candidate(kTwin.data(), VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU), kIdB, "0000:02:00.0"),
        WithId(Candidate("AMD Radeon 780M", VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU), kIdC, "0000:c4:00.0"),
        Candidate("llvmpipe", VK_PHYSICAL_DEVICE_TYPE_CPU),
        Candidate("old discrete", VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, false),
    };
    std::vector<std::string> values, labels;
    for (const GpuChoice& choice : GpuChoices(candidates)) {
        values.push_back(choice.value);
        labels.push_back(choice.label);
    }
    EXPECT_EQ(values,
              (std::vector<std::string>{Value(kTwin, kIdA), Value(kTwin, kIdB), Value("AMD Radeon 780M", kIdC)}));
    EXPECT_EQ(labels, (std::vector<std::string>{
                          "NVIDIA GeForce RTX 3060 (PCI 01:00.0)", "NVIDIA GeForce RTX 3060 (PCI 02:00.0)",
                          "AMD Radeon 780M"}));
}

TEST(VulkanResultName, NamesKnownResultsAndNumbersTheRest) {
    EXPECT_EQ(VulkanResultName(VK_ERROR_DEVICE_LOST), "VK_ERROR_DEVICE_LOST");
    EXPECT_EQ(VulkanResultName(VK_ERROR_FRAGMENTED_POOL), "VkResult -12");
}

TEST(PickSurfaceFormat, PrefersBgraThenRgbaUnorm) {
    const VkSurfaceFormatKHR srgb{VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    const VkSurfaceFormatKHR rgba{VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    const VkSurfaceFormatKHR bgra{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    const VkSurfaceFormatKHR hdr{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_HDR10_ST2084_EXT};

    EXPECT_EQ(PickSurfaceFormat(std::array{srgb, rgba, bgra}).format, VK_FORMAT_B8G8R8A8_UNORM);
    EXPECT_EQ(PickSurfaceFormat(std::array{srgb, rgba}).format, VK_FORMAT_R8G8B8A8_UNORM);
    EXPECT_EQ(PickSurfaceFormat(std::array{hdr, rgba}).format, VK_FORMAT_R8G8B8A8_UNORM);
    EXPECT_EQ(PickSurfaceFormat(std::array{srgb, hdr}).format, VK_FORMAT_B8G8R8A8_SRGB);
}

TEST(PickExtent, UsesTheSurfaceExtentWhenItHasOne) {
    VkSurfaceCapabilitiesKHR capabilities{};
    capabilities.currentExtent = {1280, 720};
    const VkExtent2D extent = PickExtent(capabilities, {640, 360});
    EXPECT_EQ(extent.width, 1280U);
    EXPECT_EQ(extent.height, 720U);
}

TEST(PickExtent, ClampsTheWindowSizeWhenTheSurfaceHasNone) {
    constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
    VkSurfaceCapabilitiesKHR capabilities{};
    capabilities.currentExtent = {kNone, kNone};
    capabilities.minImageExtent = {1, 1};
    capabilities.maxImageExtent = {4096, 2160};

    VkExtent2D extent = PickExtent(capabilities, {640, 360});
    EXPECT_EQ(extent.width, 640U);
    EXPECT_EQ(extent.height, 360U);
    extent = PickExtent(capabilities, {8000, 0});
    EXPECT_EQ(extent.width, 4096U);
    EXPECT_EQ(extent.height, 1U);
}

TEST(PickCompositeAlpha, PrefersOpaque) {
    EXPECT_EQ(PickCompositeAlpha(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR),
              VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
    EXPECT_EQ(PickCompositeAlpha(VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR | VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR),
              VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR);
    EXPECT_EQ(PickCompositeAlpha(VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR), VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR);
}

TEST(PickCompositeAlpha, LetsASeeThroughSurfaceShowWhatIsBehind) {
    EXPECT_EQ(PickCompositeAlpha(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, false),
              VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR);
    EXPECT_EQ(PickCompositeAlpha(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, false), VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
}

TEST(PresentWatch, ReportsAStalledPresentOnce) {
    constexpr std::uint64_t kStart = 1'000;
    PresentWatch watch;
    EXPECT_EQ(watch.TakeStall(kStart), std::nullopt);

    watch.Begin(kStart);
    EXPECT_EQ(watch.TakeStall(kStart + PresentWatch::kStallNs - 1), std::nullopt);
    EXPECT_EQ(watch.TakeStall(kStart + PresentWatch::kStallNs), PresentWatch::kStallNs);
    EXPECT_EQ(watch.TakeStall(kStart + 2 * PresentWatch::kStallNs), std::nullopt);

    watch.End();
    EXPECT_EQ(watch.TakeStall(kStart + 3 * PresentWatch::kStallNs), std::nullopt);
}

TEST(PresentWatch, ReportsEachStalledPresent) {
    PresentWatch watch;
    watch.Begin(10);
    EXPECT_TRUE(watch.TakeStall(10 + PresentWatch::kStallNs));
    watch.End();
    watch.Begin(20 + PresentWatch::kStallNs);
    EXPECT_EQ(watch.TakeStall(20 + PresentWatch::kStallNs), std::nullopt);
    EXPECT_EQ(watch.TakeStall(25 + 2 * PresentWatch::kStallNs), PresentWatch::kStallNs + 5);
}

TEST(PresentWatch, ATimeOfZeroStillCountsAsStarted) {
    PresentWatch watch;
    watch.Begin(0);
    EXPECT_TRUE(watch.TakeStall(PresentWatch::kStallNs + 1));
}

// Clears a frame to one colour and reads its centre pixel back.
class ClearRenderer {
public:
    explicit ClearRenderer(const VulkanDevice& device) : device_(device) {
        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = device.queue_family();
        EXPECT_EQ(vkCreateCommandPool(device.device(), &pool_info, nullptr, &pool_), VK_SUCCESS);
        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = pool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        EXPECT_EQ(vkAllocateCommandBuffers(device.device(), &allocate, &commands_), VK_SUCCESS);
        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        EXPECT_EQ(vkCreateFence(device.device(), &fence_info, nullptr, &fence_), VK_SUCCESS);

        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = 4;
        buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        EXPECT_EQ(vkCreateBuffer(device.device(), &buffer_info, nullptr, &pixel_), VK_SUCCESS);
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device.device(), pixel_, &requirements);
        VkPhysicalDeviceMemoryProperties memory{};
        vkGetPhysicalDeviceMemoryProperties(device.physical_device(), &memory);
        constexpr VkMemoryPropertyFlags kWanted =
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VkMemoryAllocateInfo memory_info{};
        memory_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        memory_info.allocationSize = requirements.size;
        memory_info.memoryTypeIndex = memory.memoryTypeCount;
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if ((requirements.memoryTypeBits & (1U << i)) != 0 &&
                (memory.memoryTypes[i].propertyFlags & kWanted) == kWanted) {
                memory_info.memoryTypeIndex = i;
                break;
            }
        }
        EXPECT_LT(memory_info.memoryTypeIndex, memory.memoryTypeCount);
        EXPECT_EQ(vkAllocateMemory(device.device(), &memory_info, nullptr, &pixel_memory_), VK_SUCCESS);
        EXPECT_EQ(vkBindBufferMemory(device.device(), pixel_, pixel_memory_, 0), VK_SUCCESS);
        EXPECT_EQ(vkMapMemory(device.device(), pixel_memory_, 0, 4, 0, &pixel_bytes_), VK_SUCCESS);
    }

    ~ClearRenderer() {
        vkDeviceWaitIdle(device_.device());
        vkDestroyBuffer(device_.device(), pixel_, nullptr);
        vkFreeMemory(device_.device(), pixel_memory_, nullptr);
        vkDestroyFence(device_.device(), fence_, nullptr);
        vkDestroyCommandPool(device_.device(), pool_, nullptr);
    }

    // The centre pixel's bytes in the image's own channel order, or nothing
    // when the swapchain's images cannot be copied from.
    // `after` runs in the same submission and takes the image as a colour attachment to PRESENT_SRC.
    std::optional<std::array<std::uint8_t, 4>> Clear(const VulkanSwapchain::Frame& frame, bool readable,
                                                     const std::array<float, 4>& colour,
                                                     std::span<const VkCommandBuffer> after = {}) {
        EXPECT_EQ(vkResetCommandBuffer(commands_, 0), VK_SUCCESS);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        EXPECT_EQ(vkBeginCommandBuffer(commands_, &begin), VK_SUCCESS);

        Transition(frame.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo attachment{};
        attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachment.imageView = frame.view;
        attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        std::memcpy(attachment.clearValue.color.float32, colour.data(), sizeof(float) * 4);
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea.extent = frame.extent;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &attachment;
        vkCmdBeginRendering(commands_, &rendering);
        vkCmdEndRendering(commands_);

        VkImageLayout layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkPipelineStageFlags2 stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkAccessFlags2 access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        if (readable) {
            Transition(frame.image, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stage, access,
                       VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            stage = VK_PIPELINE_STAGE_2_COPY_BIT;
            access = VK_ACCESS_2_TRANSFER_READ_BIT;
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageOffset = {
                static_cast<std::int32_t>(frame.extent.width / 2), static_cast<std::int32_t>(frame.extent.height / 2),
                0};
            region.imageExtent = {1, 1, 1};
            vkCmdCopyImageToBuffer(commands_, frame.image, layout, pixel_, 1, &region);
        }
        if (after.empty()) {
            Transition(frame.image, layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, stage, access, VK_PIPELINE_STAGE_2_NONE,
                       0);
        }
        EXPECT_EQ(vkEndCommandBuffer(commands_), VK_SUCCESS);

        VkSemaphoreSubmitInfo wait{};
        wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        wait.semaphore = frame.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSemaphoreSubmitInfo signal{};
        signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        signal.semaphore = frame.rendered;
        std::vector<VkCommandBufferSubmitInfo> buffers(1 + after.size());
        for (VkCommandBufferSubmitInfo& buffer : buffers) buffer.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        buffers[0].commandBuffer = commands_;
        for (std::size_t i = 0; i < after.size(); ++i) buffers[i + 1].commandBuffer = after[i];
        VkSubmitInfo2 submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.commandBufferInfoCount = static_cast<std::uint32_t>(buffers.size());
        submit.pCommandBufferInfos = buffers.data();
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        EXPECT_EQ(vkQueueSubmit2(device_.queue(), 1, &submit, fence_), VK_SUCCESS);
        EXPECT_EQ(vkWaitForFences(device_.device(), 1, &fence_, VK_TRUE, 5'000'000'000ULL), VK_SUCCESS);
        EXPECT_EQ(vkResetFences(device_.device(), 1, &fence_), VK_SUCCESS);

        if (!readable) return std::nullopt;
        std::array<std::uint8_t, 4> bytes{};
        std::memcpy(bytes.data(), pixel_bytes_, 4);
        return bytes;
    }

    std::array<std::uint8_t, 4> ReadAfter(const VulkanSwapchain::Frame& frame, VkSemaphore wait_for, std::uint32_t x,
                                          std::uint32_t y) {
        EXPECT_EQ(vkResetCommandBuffer(commands_, 0), VK_SUCCESS);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        EXPECT_EQ(vkBeginCommandBuffer(commands_, &begin), VK_SUCCESS);
        Transition(frame.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COPY_BIT, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageOffset = {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), 0};
        region.imageExtent = {1, 1, 1};
        vkCmdCopyImageToBuffer(commands_, frame.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pixel_, 1, &region);
        Transition(frame.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
        EXPECT_EQ(vkEndCommandBuffer(commands_), VK_SUCCESS);
        VkSemaphoreSubmitInfo wait{};
        wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        wait.semaphore = wait_for;
        wait.stageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        VkSemaphoreSubmitInfo signal{};
        signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        signal.semaphore = frame.rendered;
        VkCommandBufferSubmitInfo command{};
        command.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        command.commandBuffer = commands_;
        VkSubmitInfo2 submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &command;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        EXPECT_EQ(vkQueueSubmit2(device_.queue(), 1, &submit, fence_), VK_SUCCESS);
        EXPECT_EQ(vkWaitForFences(device_.device(), 1, &fence_, VK_TRUE, 5'000'000'000ULL), VK_SUCCESS);
        EXPECT_EQ(vkResetFences(device_.device(), 1, &fence_), VK_SUCCESS);
        std::array<std::uint8_t, 4> bytes{};
        std::memcpy(bytes.data(), pixel_bytes_, 4);
        return bytes;
    }

private:
    void Transition(VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 from_stage,
                    VkAccessFlags2 from_access, VkPipelineStageFlags2 to_stage, VkAccessFlags2 to_access) {
        VkImageMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        barrier.srcStageMask = from_stage;
        barrier.srcAccessMask = from_access;
        barrier.dstStageMask = to_stage;
        barrier.dstAccessMask = to_access;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = 1;
        dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands_, &dependency);
    }

    const VulkanDevice& device_;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    VkCommandBuffer commands_ = VK_NULL_HANDLE;
    VkFence fence_ = VK_NULL_HANDLE;
    VkBuffer pixel_ = VK_NULL_HANDLE;
    VkDeviceMemory pixel_memory_ = VK_NULL_HANDLE;
    void* pixel_bytes_ = nullptr;
};

class VulkanWindowTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to open a window";
        ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO)) << SDL_GetError();
        sdl_ = true;
        window_ = SDL_CreateWindow("Nightcap Vulkan test", 640, 360, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
        ASSERT_NE(window_, nullptr) << SDL_GetError();
    }

    void TearDown() override {
        if (window_ != nullptr) SDL_DestroyWindow(window_);
        if (sdl_) SDL_Quit();
    }

    VkExtent2D PixelSize() const {
        int width = 0;
        int height = 0;
        EXPECT_TRUE(SDL_GetWindowSizeInPixels(window_, &width, &height));
        return {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    }

    static void PumpEvents() {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
        }
    }

    SDL_Window* window_ = nullptr;
    bool sdl_ = false;
};

// Settings lists GPUs from an instance of its own; the game's must be among them.
TEST_F(VulkanWindowTest, TheGpuListHoldsTheGpuTheDeviceUses) {
    auto device = VulkanDevice::Create();
    ASSERT_TRUE(device) << device.error().message;
    const std::string used = Describe((*device)->physical_device()).name;
    const auto gpus = ListGpus();
    ASSERT_TRUE(gpus) << gpus.error().message;
    EXPECT_TRUE(std::ranges::any_of(*gpus, [&](const DeviceCandidate& gpu) { return gpu.usable && gpu.name == used; }))
        << used;
}

TEST_F(VulkanWindowTest, AllocatorGivesMappedBufferMemory) {
    auto device = VulkanDevice::Create();
    ASSERT_TRUE(device) << device.error().message;

    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = 4096;
    buffer_info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    VmaAllocationCreateInfo allocation_info{};
    allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
    allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VmaAllocationInfo info{};
    ASSERT_EQ(vmaCreateBuffer((*device)->allocator(), &buffer_info, &allocation_info, &buffer, &allocation, &info),
              VK_SUCCESS);
    ASSERT_NE(info.pMappedData, nullptr);
    std::memset(info.pMappedData, 0x5A, 4096);
    EXPECT_EQ(static_cast<const std::uint8_t*>(info.pMappedData)[4095], 0x5A);
    vmaDestroyBuffer((*device)->allocator(), buffer, allocation);
}

bool NvidiaDriverLoaded() {
    void* handle = dlopen("libGLX_nvidia.so.0", RTLD_NOW | RTLD_NOLOAD);
    if (handle != nullptr) dlclose(handle);
    return handle != nullptr;
}

TEST_F(VulkanWindowTest, TheNvidiaDriverStaysLoadedAfterTheDeviceGoes) {
    {
        auto device = VulkanDevice::Create();
        ASSERT_TRUE(device) << device.error().message;
        if (!NvidiaDriverLoaded()) GTEST_SKIP() << "not the NVIDIA driver";
    }
    EXPECT_TRUE(NvidiaDriverLoaded()) << "the OpenGL fallback and exit would run beside a half-unloaded driver";
}

TEST_F(VulkanWindowTest, PresentsClearedFramesAndFollowsAResize) {
    auto device = VulkanDevice::Create();
    ASSERT_TRUE(device) << device.error().message;
    auto swapchain = VulkanSwapchain::Create(**device, window_);
    ASSERT_TRUE(swapchain) << swapchain.error().message;
    VulkanSwapchain& chain = **swapchain;
    ClearRenderer renderer(**device);

    // R=1, G=0.5, B=0.25: distinct channels, so a swapped order shows.
    const std::array<float, 4> colour = {1.0F, 0.5F, 0.25F, 1.0F};
    const auto present_frames = [&](int count) {
        int presented = 0;
        for (int i = 0; i < count; ++i) {
            PumpEvents();
            const VkExtent2D pixels = PixelSize();
            chain.SetPixelSize(pixels.width, pixels.height);
            auto frame = chain.Acquire();
            ASSERT_TRUE(frame) << frame.error().message;
            if (!*frame) continue;
            const bool readable = (chain.usage() & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
            const auto pixel = renderer.Clear(**frame, readable, colour);
            if (pixel) {
                const bool bgra = (*frame)->format == VK_FORMAT_B8G8R8A8_UNORM;
                const bool rgba = (*frame)->format == VK_FORMAT_R8G8B8A8_UNORM;
                if (bgra || rgba) {
                    EXPECT_EQ((*pixel)[bgra ? 2 : 0], 255);
                    EXPECT_NEAR((*pixel)[1], 128, 1);
                    EXPECT_NEAR((*pixel)[bgra ? 0 : 2], 64, 1);
                }
            }
            const Result<void> shown = chain.Present(**frame);
            ASSERT_TRUE(shown) << shown.error().message;
            ++presented;
        }
        EXPECT_GT(presented, 0);
    };

    present_frames(20);
    EXPECT_EQ(chain.watch().TakeStall(0), std::nullopt);

    ASSERT_TRUE(SDL_SetWindowSize(window_, 800, 450)) << SDL_GetError();
    SDL_SyncWindow(window_);
    present_frames(20);
    // A tiling window manager may refuse the size; the swapchain follows
    // whatever the window ended up as.
    const VkExtent2D pixels = PixelSize();
    EXPECT_EQ(chain.extent().width, pixels.width);
    EXPECT_EQ(chain.extent().height, pixels.height);
}

std::shared_ptr<const OverlayBitmap> Square(std::uint64_t id, std::uint8_t red, std::uint8_t green) {
    auto bitmap = std::make_shared<OverlayBitmap>();
    bitmap->id = id;
    bitmap->width = 8;
    bitmap->height = 8;
    bitmap->rgba.assign(8 * 8 * 4, 0);
    for (std::size_t i = 0; i < bitmap->rgba.size(); i += 4) {
        bitmap->rgba[i] = red;
        bitmap->rgba[i + 1] = green;
        bitmap->rgba[i + 3] = 255;
    }
    return bitmap;
}

class SquareOverlay final : public OverlaySource {
public:
    void Move() {
        pieces_ =
            std::make_shared<const std::vector<OverlayPiece>>(std::vector<OverlayPiece>{{4, 0, 4, 8, 30, 0, 1.0F}});
        frame_ = nullptr;
    }
    void NoteView(std::uint32_t pixel_width, std::uint32_t pixel_height, float) override {
        if (frame_ != nullptr && seen_ == std::pair(pixel_width, pixel_height)) return;
        seen_ = {pixel_width, pixel_height};
        auto frame = std::make_shared<OverlayFrame>();
        frame->layers[0] = {
            red_, static_cast<std::int32_t>(pixel_width / 2) - 4, static_cast<std::int32_t>(pixel_height / 2) - 4,
            1.0F};
        frame->layers[1] = {green_, 4, 4, 0.5F};
        frame->layers[2] = {green_, 4, 40, 1.0F, 60, 20};
        frame->layers[3] = {halves_, 100, 100, 1.0F, 40, 8};
        frame->layers[3].pieces = pieces_;
        frame->count = 4;
        frame_ = std::move(frame);
    }
    std::shared_ptr<const OverlayFrame> Frame() const override { return frame_; }

private:
    std::shared_ptr<const OverlayBitmap> red_ = Square(1, 255, 0);
    std::shared_ptr<const OverlayBitmap> green_ = Square(2, 0, 255);
    std::shared_ptr<const OverlayBitmap> halves_ = [] {
        auto bitmap = std::make_shared<OverlayBitmap>(*Square(3, 255, 0));
        for (std::size_t i = 0; i < bitmap->rgba.size(); i += 4) {
            if (i / 4 % 8 >= 4) bitmap->rgba[i + 1] = 255;
        }
        return bitmap;
    }();
    OverlayPieces pieces_ =
        std::make_shared<const std::vector<OverlayPiece>>(std::vector<OverlayPiece>{{4, 0, 4, 8, 20, 0, 1.0F}});
    std::pair<std::uint32_t, std::uint32_t> seen_;
    std::shared_ptr<const OverlayFrame> frame_;
};

TEST_F(VulkanWindowTest, CompositorDrawsTheOverlayOverTheFrame) {
    auto device = VulkanDevice::Create();
    ASSERT_TRUE(device) << device.error().message;
    auto swapchain = VulkanSwapchain::Create(**device, window_);
    ASSERT_TRUE(swapchain) << swapchain.error().message;
    VulkanSwapchain& chain = **swapchain;
    if ((chain.usage() & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) == 0) GTEST_SKIP() << "swapchain images cannot be read";
    if (chain.format() != VK_FORMAT_B8G8R8A8_UNORM) GTEST_SKIP() << "checks BGRA8 only";
    ClearRenderer renderer(**device);
    auto compositor = OverlayCompositor::Create(**device);
    ASSERT_TRUE(compositor) << compositor.error().message;
    const auto source = std::make_shared<SquareOverlay>();
    SetOverlaySource(source);

    // Enough frames to come back to every image, before and after the move.
    constexpr int kFrames = 24, kMoved = 12;
    int checked = 0, reused = 0;
    std::map<std::uint32_t, VkCommandBuffer> last;
    for (int i = 0; i < 2 * kFrames && checked < kFrames; ++i) {
        PumpEvents();
        const VkExtent2D pixels = PixelSize();
        chain.SetPixelSize(pixels.width, pixels.height);
        auto frame = chain.Acquire();
        ASSERT_TRUE(frame) << frame.error().message;
        if (!*frame) continue;
        const VulkanSwapchain::Frame& image = **frame;
        if (checked == kMoved) source->Move();
        const std::shared_ptr<const OverlayFrame> shown = OverlayCompositor::Showing(window_, image.extent);
        ASSERT_NE(shown, nullptr);
        auto commands = (*compositor)->Prepare(image, shown);
        ASSERT_TRUE(commands) << commands.error().message;
        ASSERT_FALSE(commands->empty());
        if (const auto [at, first] = last.try_emplace(image.index, commands->back()); !first) {
            EXPECT_EQ(commands->size(), 1U) << "uploaded a picture it already had";
            EXPECT_EQ(at->second, commands->back());
            ++reused;
        }
        renderer.Clear(image, false, {0.0F, 0.0F, 1.0F, 1.0F}, *commands);
        (*compositor)->Submitted(image.index, GpuUse{});  // Clear waited for it
        const auto inside = renderer.ReadAfter(image, image.rendered, image.extent.width / 2, image.extent.height / 2);
        EXPECT_EQ(inside, (std::array<std::uint8_t, 4>{0, 0, 255, 255}));
        const auto faded = renderer.ReadAfter(image, image.rendered, 6, 6);
        EXPECT_NEAR(faded[0], 128, 2);
        EXPECT_NEAR(faded[1], 128, 2);
        EXPECT_EQ(faded[2], 0);
        const auto stretched = renderer.ReadAfter(image, image.rendered, 60, 58);
        EXPECT_EQ(stretched, (std::array<std::uint8_t, 4>{0, 255, 0, 255}));
        constexpr std::array<std::uint8_t, 4> kPiece{0, 255, 255, 255}, kBare{255, 0, 0, 255};
        const bool moved = checked >= kMoved;
        EXPECT_EQ(renderer.ReadAfter(image, image.rendered, 121, 102), moved ? kBare : kPiece);
        EXPECT_EQ(renderer.ReadAfter(image, image.rendered, 131, 102), moved ? kPiece : kBare);
        const auto beside = renderer.ReadAfter(image, image.rendered, 101, 102);
        EXPECT_EQ(beside, (std::array<std::uint8_t, 4>{255, 0, 0, 255}));
        const auto outside = renderer.ReadAfter(image, image.rendered, 20, 20);
        EXPECT_EQ(outside, (std::array<std::uint8_t, 4>{255, 0, 0, 255}));
        ASSERT_TRUE(chain.Present(image));
        ++checked;
    }
    EXPECT_EQ(checked, kFrames);
    EXPECT_GT(reused, 0);
    SetOverlaySource(nullptr);
}

// SDL opens libwayland-client privately, so its symbols aren't global.
void* WaylandSymbol(const char* name) {
    static void* const library = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_NOLOAD);
    return library != nullptr ? dlsym(library, name) : nullptr;
}

int WaylandError(SDL_Window* window) {
    void* display =
        SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    using GetError = int (*)(void*);
    const auto get_error = reinterpret_cast<GetError>(WaylandSymbol("wl_display_get_error"));
    return display != nullptr && get_error != nullptr ? get_error(display) : 0;
}

void CommitSurface(SDL_Window* window) {
    void* surface =
        SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
    using Marshal = void* (*)(void*, std::uint32_t, const void*, std::uint32_t, std::uint32_t, ...);
    using Version = std::uint32_t (*)(void*);
    static const auto marshal = reinterpret_cast<Marshal>(WaylandSymbol("wl_proxy_marshal_flags"));
    static const auto version = reinterpret_cast<Version>(WaylandSymbol("wl_proxy_get_version"));
    constexpr std::uint32_t kCommit = 6;
    if (surface != nullptr && marshal != nullptr && version != nullptr)
        marshal(surface, kCommit, nullptr, version(surface), 0);
}

void PumpWindowEvents() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
    }
}

struct RaceOutcome {
    int wayland_error = 0;
    std::string failure;
    int presented = 0;
    int calls = 0;
};

// Presents on a second thread while `call` runs on this one, as the game's present thread and SDL's do.
RaceOutcome RaceWithPresents(SDL_Window* window, std::chrono::milliseconds length, std::chrono::microseconds gap,
                             const std::function<void(int)>& call) {
    RaceOutcome outcome;
    auto device = VulkanDevice::Create();
    if (!device) {
        outcome.failure = device.error().message;
        return outcome;
    }
    auto swapchain = VulkanSwapchain::Create(**device, window);
    if (!swapchain) {
        outcome.failure = swapchain.error().message;
        return outcome;
    }
    VulkanSwapchain& chain = **swapchain;
    ClearRenderer renderer(**device);
    const std::array<float, 4> colour = {0.2F, 0.1F, 0.3F, 1.0F};

    std::atomic<bool> stop{false};
    std::atomic<int> presented{0};
    std::atomic<bool> failed{false};
    std::string failure;
    std::thread presenter([&] {
        while (!stop.load()) {
            auto frame = chain.Acquire();
            if (!frame) {
                failure = frame.error().message;
                failed.store(true);
                return;
            }
            if (!*frame) continue;
            renderer.Clear(**frame, false, colour);
            if (const Result<void> shown = chain.Present(**frame); !shown) {
                failure = shown.error().message;
                failed.store(true);
                return;
            }
            presented.fetch_add(1);
        }
    });
    const auto until = std::chrono::steady_clock::now() + length;
    int error = 0;
    int i = 0;
    for (; std::chrono::steady_clock::now() < until && error == 0 && !failed.load(); ++i) {
        call(i);
        std::this_thread::sleep_for(gap);
        if (i % 10 == 0) {
            PumpWindowEvents();
            error = WaylandError(window);
        }
    }
    PumpWindowEvents();
    stop.store(true);
    presenter.join();
    outcome.wayland_error = error != 0 ? error : WaylandError(window);
    outcome.failure = failure;
    outcome.presented = presented.load();
    outcome.calls = i;
    return outcome;
}

// Without the present lock this fails within 400 ms on KWin with NVIDIA: syncobj error 3 or 5.
TEST_F(VulkanWindowTest, SdlCommitsDuringPresentsKeepTheConnection) {
    if (std::string_view(SDL_GetCurrentVideoDriver()) != "wayland") GTEST_SKIP() << "Wayland only";
    ASSERT_NE(WaylandSymbol("wl_proxy_marshal_flags"), nullptr);
    // Back-to-back holds would starve the presents; SDL commits are far rarer than this.
    const RaceOutcome outcome =
        RaceWithPresents(window_, std::chrono::seconds(3), std::chrono::microseconds(100), [&](int) {
            const SurfaceCommits::Hold commits = WindowSurfaceCommits().ForCommit();
            CommitSurface(window_);
        });
    EXPECT_EQ(outcome.wayland_error, 0) << "the compositor ended the connection";
    EXPECT_TRUE(outcome.failure.empty()) << outcome.failure;
    EXPECT_GT(outcome.presented, 100);
}

struct UnlockedCall {
    const char* name;
    void (*run)(SDL_Window* window, int i);
};

// SDL window calls the game makes without the commit lock. Each must leave the window surface's commits to the
// present; if an SDL update changes that, the compositor ends the connection here first. An unlocked raw commit
// fails this within 500 calls on KWin with NVIDIA.
const UnlockedCall kUnlockedCalls[] = {
    {"SetWindowSize", [](SDL_Window* w, int i) { SDL_SetWindowSize(w, i % 2 == 0 ? 640 : 652, 360); }},
    {"SetWindowPosition", [](SDL_Window* w, int i) { SDL_SetWindowPosition(w, 40 + i % 2 * 8, 40); }},
    {"MinimizeRestore",
     [](SDL_Window* w, int i) { i % 2 == 0 ? (void)SDL_MinimizeWindow(w) : (void)SDL_RestoreWindow(w); }},
    {"RelativeMouseMode", [](SDL_Window* w, int i) { SDL_SetWindowRelativeMouseMode(w, i % 2 == 0); }},
    {"SetWindowTitle", [](SDL_Window* w, int i) { SDL_SetWindowTitle(w, i % 2 == 0 ? "Nightcap a" : "Nightcap b"); }},
    {"CursorShape",
     [](SDL_Window*, int i) {
         // Made again each run: the fixture's SDL_Quit frees cursors.
         static SDL_Cursor* pointer = nullptr;
         if (i == 0) pointer = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
         SDL_SetCursor(i % 2 == 0 ? SDL_GetDefaultCursor() : pointer);
     }},
    {"ShowHideCursor", [](SDL_Window*, int i) { i % 2 == 0 ? (void)SDL_HideCursor() : (void)SDL_ShowCursor(); }},
};

void PrintTo(const UnlockedCall& call, std::ostream* out) { *out << call.name; }

class UnlockedSdlCallTest : public VulkanWindowTest, public ::testing::WithParamInterface<UnlockedCall> {};

TEST_P(UnlockedSdlCallTest, LeavesTheConnectionOpenDuringPresents) {
    if (std::string_view(SDL_GetCurrentVideoDriver()) != "wayland") GTEST_SKIP() << "Wayland only";
    const UnlockedCall call = GetParam();
    const RaceOutcome outcome = RaceWithPresents(window_, std::chrono::seconds(2), std::chrono::microseconds(500),
                                                 [&](int i) { call.run(window_, i); });
    EXPECT_EQ(outcome.wayland_error, 0) << call.name << " ended the connection after " << outcome.calls << " calls";
    EXPECT_TRUE(outcome.failure.empty()) << outcome.failure;
    EXPECT_GT(outcome.calls, 100);
}

INSTANTIATE_TEST_SUITE_P(SdlCalls, UnlockedSdlCallTest, ::testing::ValuesIn(kUnlockedCalls),
                         [](const ::testing::TestParamInfo<UnlockedCall>& param) { return param.param.name; });

}  // namespace
}  // namespace nightcap::graphics
