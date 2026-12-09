// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Frame generation inside the client's frame. Once FSR 3.1 has drawn the
// scene to the screen, the screen is copied before its first UI draw. At
// commit the frame between the last one and this is made from those copies,
// with the UI taken from the finished frame, and drawn into a spare drawable
// that is shown half a frame before this one.

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <utility>

#include "command_state.h"
#include "gpu_timing.h"
#include "nightcap/graphics/pacing.h"
#include "nightcap/metal/command.h"
#include "nightcap/metal/layer.h"
#include "nightcap/upscale/frame_gen.h"
#include "nightcap/upscale/upscaler.h"
#include "scene_upscale.h"

namespace nightcap::metal {
namespace {

constexpr std::uint64_t kStallNs = 100'000'000;

bool Same(VkExtent2D a, VkExtent2D b) { return a.width == b.width && a.height == b.height; }

// NIGHTCAP_FRAMEGEN_SPARES=1: how each frame that should be shown went, every
// 600 of them. Counted under the upscaler's lock.
struct SpareCounts {
    bool on = std::getenv("NIGHTCAP_FRAMEGEN_SPARES") != nullptr;
    std::uint64_t in_place = 0, blitted = 0, none = 0;

    void Count(bool direct, bool spare, bool in_place_now) {
        if (!on) return;
        (in_place_now ? in_place : spare ? blitted : none) += 1;
        if ((in_place + blitted + none) % 600 != 0) return;
        std::fprintf(stderr, "[framegen] spares (%s): %llu in place, %llu blitted, %llu with no spare\n",
                     direct ? "in place" : "copies", static_cast<unsigned long long>(in_place),
                     static_cast<unsigned long long>(blitted), static_cast<unsigned long long>(none));
    }
};

SpareCounts& Spares() {
    static SpareCounts counts;
    return counts;
}

VkExtent2D SizeOf(const Texture& texture) {
    const VkExtent3D level = texture.LevelExtent(0);
    return {level.width, level.height};
}

// An image like `like`, kept while its format and size stay the same.
Result<std::shared_ptr<Texture>> Kept(std::shared_ptr<Texture>& kept, const std::shared_ptr<Device>& device,
                                      const Texture& like) {
    const VkExtent2D size = SizeOf(like);
    if (kept != nullptr && kept->descriptor().pixel_format == like.descriptor().pixel_format &&
        Same(SizeOf(*kept), size)) {
        return kept;
    }
    kept.reset();
    TextureDescriptor descriptor;
    descriptor.pixel_format = like.descriptor().pixel_format;
    descriptor.width = size.width;
    descriptor.height = size.height;
    descriptor.usage = kTextureUsageShaderRead;
    descriptor.storage = StorageMode::kPrivate;
    NIGHTCAP_TRY(made, Texture::Create(device, descriptor));
    kept = std::move(made);
    return kept;
}

// Both in transfer layouts, the same size.
void Copy(VkCommandBuffer commands, const Texture& from, const Texture& to) {
    const VkImageSubresourceLayers layers{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    const VkExtent2D size = SizeOf(from);
    const VkImageCopy region{layers, {}, layers, {}, {size.width, size.height, 1}};
    vkCmdCopyImage(commands, from.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to.image(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

// FSR 3.1's images were written earlier in the frame, and the generator's
// result is read by a blit next.
void AllBefore(VkCommandBuffer commands) {
    VkMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

// Once a frame: the GPU's recent cost against the time between frames.
void CheckHeadroom(FrameGenState& g) {
    const std::uint64_t now_ns = graphics::pacing::Now();
    const std::uint64_t gap_ns = now_ns - std::exchange(g.last_frame_ns, now_ns);
    if (gap_ns >= kStallNs) return;
    const double gap_ms = static_cast<double>(gap_ns) / 1e6;
    g.interval_ms = g.interval_ms == 0.0 ? gap_ms : g.interval_ms * 0.9 + gap_ms * 0.1;
    const gpu_timing::FrameCost cost = gpu_timing::RecentFrameCost();
    if (cost.busy_ms <= 0.0) return;
    // Only depth and motion from the camera can be worked out at half size.
    const upscale::FrameGenGuard::Change change =
        g.guard.Step({g.interval_ms, cost.busy_ms, cost.generation_ms, !g.borrows_fsr});
    if (change == upscale::FrameGenGuard::Change::kNone) return;
    const char* what = change == upscale::FrameGenGuard::Change::kHalved ? "half-size motion, it would otherwise pause"
                       : g.guard.paused() ? "paused, it would show fewer frames or fall under 60 real fps"
                                          : "resumed";
    std::fprintf(stderr,
                 "[framegen] %s: %.0f real fps, GPU busy %.2f ms of each %.2f ms frame, %.2f ms of it generating\n",
                 what, 1000.0 / g.interval_ms, cost.busy_ms, g.interval_ms, cost.generation_ms);
}

}

bool SceneUpscaler::WantsGeneration(const upscale::Upscaler* chosen, VkExtent2D render, VkExtent2D display,
                                    const upscale::Reprojection& camera, const std::shared_ptr<Texture>& depth,
                                    const Texture& screen) {
    FrameGenState& g = frame_gen_;
    g.due = false;
    g.depth.reset();
    if (g.failed || g.guard.paused()) return false;
    // FSR 3.1 has dilated depth and motion already; anything else gives the client's depth.
    const bool borrows_fsr = chosen != nullptr && chosen->dilated().has_value();
    const char* why_not = nullptr;
    if (!borrows_fsr && depth == nullptr) {
        why_not = "the 3D scene has no depth";
    } else if (!Same(display, SizeOf(screen))) {
        why_not = "the 3D scene does not fill the window";
    } else if (screen.owner() == nullptr || !screen.owner()->Copyable()) {
        why_not = "the window's images cannot be copied";
    }
    if (why_not != nullptr) {
        if (!std::exchange(g.told_why_not, true)) std::fprintf(stderr, "[framegen] waiting: %s\n", why_not);
        return false;
    }
    if (g.generator == nullptr) {
        const graphics::VulkanDevice& vulkan = device_.vulkan();
        if (const char* missing = upscale::FrameGen::Unsupported(vulkan)) {
            std::fprintf(stderr, "[framegen] off: the GPU lacks %s\n", missing);
            g.failed = true;
            return false;
        }
        Result<std::unique_ptr<upscale::FrameGen>> made = upscale::FrameGen::Create(vulkan, device_.queue_lock());
        if (!made) {
            std::fprintf(stderr, "[framegen] off: %s\n", made.error().message.c_str());
            g.failed = true;
            return false;
        }
        g.generator = std::move(*made);
        std::fprintf(stderr, "[framegen] on: one generated frame before each real one, %ux%u\n", display.width,
                     display.height);
    }
    g.due = true;
    g.borrows_fsr = borrows_fsr;
    if (!borrows_fsr) g.depth = depth;
    g.render = render;
    g.display = display;
    g.camera = camera;
    return true;
}

void CommandBuffer::TakeHudless() {
    State& state = *state_;
    PassScene& scene = state.scene;
    if (!std::exchange(scene.hudless_due, false)) return;
    Texture& screen = *scene.color;
    SceneUpscaler& upscaler = state.device->upscaler();
    std::shared_ptr<Texture> hudless;
    {
        const std::lock_guard guard(upscaler.lock());
        FrameGenState& g = upscaler.frame_gen();
        Result<std::shared_ptr<Texture>> made = Kept(g.hudless, state.device, screen);
        if (!made) {
            std::fprintf(stderr, "[framegen] off: no image for the screen before its UI: %s\n",
                         made.error().message.c_str());
            g.failed = true;
            g.due = false;
            return;
        }
        hudless = *made;
        g.taken = true;
    }
    const VkCommandBuffer commands = state.submission.recording.commands;
    if (state.pass_state->rendering) {
        state.StopRendering();
        ++state.counts.splits;
    }
    if (state.trace.on()) state.trace.Step(commands, state.device->vulkan(), "hudless copy");
    state.Transition(commands, screen, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    state.Transition(commands, *hudless, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    state.Touch(hudless);
    Copy(commands, screen, *hudless);
    state.Transition(commands, screen, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (state.trace.on()) state.trace.Step(commands, state.device->vulkan(), nullptr);
}

void CommandBuffer::GenerateFrame(Layer::Drawable& drawable, bool allowed) {
    State& state = *state_;
    SceneUpscaler& upscaler = state.device->upscaler();
    const std::lock_guard guard(upscaler.lock());
    FrameGenState& g = upscaler.frame_gen();
    CheckHeadroom(g);
    const bool taken = std::exchange(g.taken, false);
    const bool due = std::exchange(g.due, false);
    const std::shared_ptr<Texture> depth = std::exchange(g.depth, nullptr);
    Texture& screen = *drawable.texture;
    if (!allowed || !taken || !due || g.guard.paused() || g.generator == nullptr ||
        !Same(SizeOf(screen), SizeOf(*g.hudless))) {
        g.history = false;
        return;
    }
    std::optional<upscale::DilatedScene> dilated;
    if (g.borrows_fsr) {
        // FSR 3.1 ran this frame, so this never makes an upscaler.
        upscale::Upscaler* const chosen = upscaler.Upscaler();
        dilated = chosen != nullptr ? chosen->dilated() : std::nullopt;
    }
    if (!dilated && depth == nullptr) {
        g.history = false;
        return;
    }
    // Shaders read the finished frame where it is and write the generated one
    // into the spare drawable; else both are copied.
    const bool direct = drawable.layer->ShaderAccess() && !drawable.scaled;
    std::shared_ptr<Texture> finished;
    if (direct) {
        g.finished.reset();
    } else {
        Result<std::shared_ptr<Texture>> kept = Kept(g.finished, state.device, screen);
        if (!kept) {
            std::fprintf(stderr, "[framegen] off: no image for the finished frame: %s\n", kept.error().message.c_str());
            g.failed = true;
            g.history = false;
            return;
        }
        finished = *kept;
    }
    const VkCommandBuffer commands = state.submission.recording.commands;
    const VkQueryPool timing = state.submission.recording.timing;
    std::function<void(const char*)> step;
    if (state.trace.on()) {
        step = [&state, commands](const char* name) { state.trace.Step(commands, state.device->vulkan(), name); };
    }
    gpu_timing::Write(commands, timing, gpu_timing::kGenerateStart);
    Texture& hudless = *g.hudless;
    if (finished != nullptr) {
        if (step) step("finished copy");
        state.Transition(commands, screen, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        state.Transition(commands, *finished, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        state.Touch(finished);
        Copy(commands, screen, *finished);
        state.Transition(commands, *finished, VK_IMAGE_LAYOUT_GENERAL);
    } else {
        state.Transition(commands, screen, VK_IMAGE_LAYOUT_GENERAL);
    }
    state.Transition(commands, hudless, VK_IMAGE_LAYOUT_GENERAL);
    state.Touch(g.hudless);
    AllBefore(commands);

    // Without a frame before it, the generator only takes this one in.
    const bool shown = g.history && !g.camera.reset;
    upscale::FrameGenInputs inputs;
    inputs.color_image = hudless.image();
    inputs.color = hudless.view();
    inputs.color_layout = VK_IMAGE_LAYOUT_GENERAL;
    inputs.color_format = hudless.format().format;
    inputs.presented = finished != nullptr ? finished->view() : screen.view();
    inputs.presented_layout = VK_IMAGE_LAYOUT_GENERAL;
    std::shared_ptr<Layer::Drawable> spare = direct && shown ? drawable.layer->SpareDrawable() : nullptr;
    // A spare from a rebuilt swapchain can differ in size; it is blitted instead.
    const bool in_place = spare != nullptr && !spare->scaled && Same(SizeOf(*spare->texture), g.display);
    if (in_place) {
        state.Transition(commands, *spare->texture, VK_IMAGE_LAYOUT_GENERAL);
        state.Touch(spare->texture);
        inputs.output = spare->texture->view();
    }
    // Written in place but no window image is free: nothing would show it.
    inputs.discard = !shown || (direct && spare == nullptr);
    inputs.dilated = dilated;
    if (!dilated) {
        state.Transition(commands, *depth, ShaderImageLayout(*depth));
        state.Touch(depth);
        inputs.scene_depth = depth->view();
        inputs.scene_depth_layout = state.LayoutOf(*depth);
        inputs.scene_depth_samples = depth->descriptor().sample_count;
    }
    inputs.render = g.render;
    inputs.display = g.display;
    inputs.half_size_motion = g.guard.halved();
    // Looked the same in game on moving characters and objects, at 40% of the flow's cost.
    inputs.coarse_flow = true;
    inputs.camera = g.camera;
    inputs.camera.reset = !shown;
    inputs.step = step;
    const Result<void> made = g.generator->Record(commands, inputs);
    g.history = made.has_value();
    if (!made) std::fprintf(stderr, "[framegen] skipped a frame: %s\n", made.error().message.c_str());
    if (!made && spare != nullptr) {
        drawable.layer->Abandon(*spare);
        spare.reset();
    }
    if (made && shown && !direct) spare = drawable.layer->SpareDrawable();

    if (shown) Spares().Count(direct, spare != nullptr, spare != nullptr && in_place);
    if (spare != nullptr && in_place) {
        if (step) step("generated frame");
        AllBefore(commands);
        spare->is_generated = true;
        drawable.generated = std::move(spare);
    } else if (spare != nullptr) {
        if (step) step("generated frame");
        Texture& target = *spare->texture;
        state.Transition(commands, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        state.Touch(spare->texture);
        AllBefore(commands);
        const VkExtent2D to = SizeOf(target);
        VkImageBlit region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.srcOffsets[1] = {
            static_cast<std::int32_t>(g.display.width), static_cast<std::int32_t>(g.display.height), 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstOffsets[1] = {static_cast<std::int32_t>(to.width), static_cast<std::int32_t>(to.height), 1};
        vkCmdBlitImage(commands, g.generator->output_image(), VK_IMAGE_LAYOUT_GENERAL, target.image(),
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
        spare->is_generated = true;
        drawable.generated = std::move(spare);
    }
    if (step) step(nullptr);
    gpu_timing::Write(commands, timing, gpu_timing::kGenerateEnd);
}

}
