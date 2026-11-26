// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vr_launch.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

#include "nightcap/darwin/forcefeedback.h"
#include "nightcap/darwin/metal_texture.h"
#include "nightcap/metal/command.h"
#include "nightcap/metal/device.h"
#include "nightcap/metal/resources.h"
#include "nightcap/vr/headset.h"
#include "patches/patches.h"

namespace nightcap::run {
namespace {

static_assert(sizeof(vr::ClientState) == kVrStateSize);

constexpr std::chrono::seconds kAutoBudget{2}, kOnBudget{10};
constexpr std::chrono::seconds kPerfPeriod{5};
constexpr const char* kToolbarFlags[] = {"FFlagLuaAppIECVREnabled8", "FFlagEnableUIManagerPackgify8",
                                         "FFlagSpatialUIEnableDrag"};
// The Avatar page puts the character 6 studs ahead at head height, not at the
// player's feet; startup renders continuously rather than at 1 Hz, which froze
// head tracking in the menus; the eyes render at the headset's full size.
// The desktop side panel behind the hamburger can't be used with the VR
// pointer.
constexpr std::pair<const char*, const char*> kSessionFlags[] = {{"FFlagFixVRAvatarPlacement", "True"},
                                                                 {"FFlagSlowDownRendering", "False"},
                                                                 {"FFlagDebugDisableDRS", "True"},
                                                                 {"FFlagVRHaptics", "True"},
                                                                 {"FFlagEnableFlyoutSidePanel15", "False"},
                                                                 {"FFlagEnableFlyoutOnNavRail", "False"}};
constexpr const char* kAppPolicy = "FStringAppConfigurationOverrideAppPolicy";
// With the side panel off, the More page replaces it, but the Mac policy lists
// almost nothing there; these are the entries in the client's default policy.
constexpr const char* kMorePage = R"({"Navigation":["Catalog","Blackbird","RM","Profile","Friends","Groups","Inventory",
"Messages","TheHunt","CreateGames","Blog","Learn","Settings","About","SafetySupport","LoginCode","ReportLogs"],
"Action":["LogOut"]})";

// Left alive to exit: the runtime owns images on the device, which outlives main.
vr::Headset* g_headset = nullptr;
// The device OpenXR made; a device made after its hooks failed is not it.
std::atomic<VkDevice> g_xr_device{VK_NULL_HANDLE};

struct Perf {
  std::mutex lock;
  bool on = false;
  std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
  double update_ms = 0, record_ms = 0;
  int frames = 0, shown = 0;
};
Perf& perf() {
  static auto* held = new Perf;
  return *held;
}

double Ms(std::chrono::steady_clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

void NoteFrame(double update_ms, double record_ms, bool shown) {
  Perf& p = perf();
  if (!p.on) return;
  const std::lock_guard guard(p.lock);
  p.update_ms += update_ms;
  p.record_ms += record_ms;
  p.frames += update_ms > 0 ? 1 : 0;
  p.shown += shown ? 1 : 0;
  const auto now = std::chrono::steady_clock::now();
  if (now - p.since < kPerfPeriod || p.frames == 0) return;
  const double seconds = std::chrono::duration<double>(now - p.since).count();
  std::fprintf(stderr,
               "[perf] vr: %.1f frames/s to the headset, %.1f updates/s, update %.2f ms (waits on the headset), "
               "record %.3f ms\n",
               p.shown / seconds, p.frames / seconds, p.update_ms / p.frames,
               p.shown > 0 ? p.record_ms / p.shown : 0.0);
  p.update_ms = p.record_ms = 0;
  p.frames = p.shown = 0;
  p.since = now;
}

std::unique_ptr<vr::Headset> OpenWithin(const vr::Options& options, std::chrono::seconds budget, std::string* why) {
  struct Probe {
    std::mutex lock;
    std::condition_variable done_signal;
    bool done = false;
    std::unique_ptr<vr::Headset> headset;
    std::string why;
  };
  // A probe that times out keeps running beside the game, so it must not touch the environment.
  if (!vr::Headset::PrepareLoader(options, why)) return nullptr;
  auto probe = std::make_shared<Probe>();
  std::thread([probe, options] {
    std::string reason;
    std::unique_ptr<vr::Headset> headset = vr::Headset::OpenPrepared(options, &reason);
    const std::lock_guard guard(probe->lock);
    probe->headset = std::move(headset);
    probe->why = std::move(reason);
    probe->done = true;
    probe->done_signal.notify_all();
  }).detach();
  std::unique_lock guard(probe->lock);
  if (!probe->done_signal.wait_for(guard, budget, [&] { return probe->done; })) {
    *why = "the OpenXR runtime did not answer within " + std::to_string(budget.count()) + " s";
    return nullptr;
  }
  *why = probe->why;
  return std::move(probe->headset);
}

vr::Options OptionsFrom(const config::VrSettings& settings) {
  vr::Options options;
  options.runtime = settings.runtime;
  options.render_scale = settings.render_scale;
  if (settings.frame_rate_limit.mode == config::FrameRateLimit::Mode::kFixed) {
    options.frame_rate_cap = settings.frame_rate_limit.fixed_fps;
  }
  options.grip_pose = settings.hand_pose == config::VrHandPose::kGrip;
  options.hand_pitch = settings.hand_pitch;
  options.world_scale = settings.world_scale;
  if (settings.srgb != config::VrSrgb::kAuto) options.srgb = settings.srgb == config::VrSrgb::kOn;
  return options;
}

void EndFrame(void* command_buffer);

VrDeviceCalls Calls() {
  VrDeviceCalls calls;
  calls.active = [] { return g_headset->Active(); };
  calls.eye_size = [](std::uint32_t* width, std::uint32_t* height) {
    const VkExtent2D size = g_headset->eye_size();
    *width = size.width;
    *height = size.height;
  };
  calls.update = [](void* state) {
    const auto started = std::chrono::steady_clock::now();
    g_headset->Update(*static_cast<vr::ClientState*>(state));
    NoteFrame(Ms(std::chrono::steady_clock::now() - started), 0, false);
  };
  calls.haptic = [](int hand, float amplitude) { g_headset->Haptic(hand, amplitude); };
  calls.recenter = [] { g_headset->Recenter(); };
  calls.end_frame = EndFrame;
  return calls;
}

// Logs each reason a frame skipped the headset, once.
void Skipped(std::atomic<bool>& said, const char* why) {
  if (!said.exchange(true)) std::fprintf(stderr, "[vr] a frame skipped the headset: %s\n", why);
}

using Eyes = std::array<std::shared_ptr<metal::Texture>, 2>;

VkExtent2D SizeOf(const metal::Texture& texture) {
  const metal::TextureDescriptor& descriptor = texture.descriptor();
  return {static_cast<std::uint32_t>(descriptor.width), static_cast<std::uint32_t>(descriptor.height)};
}

// The desktop view: the left eye, letterboxed into the window.
void DrawMirror(metal::FrameRecording& frame, const std::shared_ptr<metal::Texture>& eye,
                const std::shared_ptr<metal::Texture>& window) {
  const VkExtent2D from = SizeOf(*eye), to = SizeOf(*window);
  if (to.width == 0 || to.height == 0) return;
  // Cleared first, so a window image is never shown with nothing in it.
  frame.Use(window, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  const VkClearColorValue black{};
  vkCmdClearColorImage(frame.commands(), window->image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
  if (from.width == 0 || from.height == 0) return;
  const double scale = std::min(static_cast<double>(to.width) / from.width, static_cast<double>(to.height) / from.height);
  const auto width = static_cast<std::int32_t>(from.width * scale), height = static_cast<std::int32_t>(from.height * scale);
  const std::int32_t x = (static_cast<std::int32_t>(to.width) - width) / 2;
  const std::int32_t y = (static_cast<std::int32_t>(to.height) - height) / 2;
  VkImageBlit blit{};
  blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  blit.srcOffsets[1] = {static_cast<std::int32_t>(from.width), static_cast<std::int32_t>(from.height), 1};
  blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  blit.dstOffsets[0] = {x, y, 0};
  blit.dstOffsets[1] = {x + width, y + height, 1};
  // The clear and the blit both write the image.
  VkMemoryBarrier barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  vkCmdPipelineBarrier(frame.commands(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1,
                       &barrier, 0, nullptr, 0, nullptr);
  vkCmdBlitImage(frame.commands(), eye->image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, window->image(),
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
}

// May run on the encoding thread: it reads only what EndFrame resolved.
void Record(metal::FrameRecording& frame, const Eyes& eyes, const std::shared_ptr<metal::Texture>& mirror) {
  const auto started = std::chrono::steady_clock::now();
  vr::EyeImage images[2];
  for (std::size_t eye = 0; eye < 2; ++eye) {
    frame.Use(eyes[eye], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const metal::TextureDescriptor& descriptor = eyes[eye]->descriptor();
    images[eye] = {eyes[eye]->image(), eyes[eye]->format().format,
                   {static_cast<std::uint32_t>(descriptor.width), static_cast<std::uint32_t>(descriptor.height)}};
  }
  // False is routine (no headset frame due, or the runtime says not to
  // render); real failures are logged where they happen.
  const bool shown = g_headset->Record(frame.commands(), images);
  if (mirror != nullptr) DrawMirror(frame, eyes[0], mirror);
  NoteFrame(0, Ms(std::chrono::steady_clock::now() - started), shown);
}

// On the client's thread, before it commits; the encoding thread must not
// read the client's eye objects.
void EndFrame(void* command_buffer) {
  static std::atomic<bool> no_eyes{false}, not_metal{false}, no_buffer{false};
  void* ids[2] = {};
  if (!vr_eye_textures(ids)) return Skipped(no_eyes, "the client has no eye textures");
  Eyes eyes = {darwin::metal_texture_of(ids[0]), darwin::metal_texture_of(ids[1])};
  if (eyes[0] == nullptr || eyes[1] == nullptr) return Skipped(not_metal, "an eye texture is not a Metal texture");
  std::shared_ptr<metal::Texture> mirror = darwin::metal_mirror_target(command_buffer);
  auto hook = std::make_shared<metal::CommitHook>();
  hook->record = [eyes = std::move(eyes), mirror = std::move(mirror)](metal::FrameRecording& frame) {
    Record(frame, eyes, mirror);
  };
  hook->submitted = [](bool ok) { g_headset->Submitted(ok); };
  if (!darwin::metal_on_commit(command_buffer, std::move(hook))) {
    Skipped(no_buffer, "the frame has no Metal command buffer");
  }
}

void StartSession(metal::Device& device) {
  static std::once_flag once;
  std::call_once(once, [&device] {
    const graphics::VulkanDevice& vulkan = device.vulkan();
    if (vulkan.device() != g_xr_device.load()) {
      std::fputs("[vr] OpenXR did not make the Vulkan device; staying on the desktop\n", stderr);
      return;
    }
    std::string why;
    if (!g_headset->Start(vulkan.instance(), vulkan.physical_device(), vulkan.device(), vulkan.queue_family(),
                          &device.queue_lock(), &why)) {
      std::fprintf(stderr, "[vr] %s; staying on the desktop\n", why.c_str());
    }
  });
}

}

// The client drops local flags outside Roblox's allowlist, which none of the
// VR ones are on.
static void AllowVrFlags(std::uintptr_t header_address) {
  static const std::vector<std::string_view> names = [] {
    std::vector<std::string_view> all = {kAppPolicy};
    for (const auto& [name, value] : kSessionFlags) all.emplace_back(name);
    for (const char* name : kToolbarFlags) all.emplace_back(name);
    return all;
  }();
  install_flag_allowance(header_address, names);
}

bool StartVr(const config::VrSettings& settings, std::uintptr_t header_address, bool headless) {
  if (settings.mode == config::VrMode::kOff) return false;
  if (!darwin::metal_offered()) {
    std::fputs("[vr] VR needs Metal, and NIGHTCAP_METAL=0 is set; starting on the desktop\n", stderr);
    return false;
  }
  if (headless) {
    VrDeviceCalls inert;
    inert.active = [] { return false; };
    if (install_vr_patches(header_address, inert)) std::fputs("[vr] headless: no headset, the desktop path stays\n", stderr);
    return false;
  }
  const bool asked = settings.mode == config::VrMode::kOn;
  std::string why;
  std::unique_ptr<vr::Headset> headset = OpenWithin(OptionsFrom(settings), asked ? kOnBudget : kAutoBudget, &why);
  if (headset == nullptr) {
    std::fprintf(stderr, "[vr] %s; starting on the desktop\n", why.c_str());
    return false;
  }
  g_headset = headset.get();
  if (!install_vr_patches(header_address, Calls())) {
    g_headset = nullptr;
    return false;
  }
  headset.release();
  AllowVrFlags(header_address);
  const char* perf_env = std::getenv("NIGHTCAP_VR_PERF");
  perf().on = perf_env != nullptr && std::string_view(perf_env) == "1";
  graphics::VulkanCreateHooks vulkan_hooks = g_headset->VulkanHooks();
  vulkan_hooks.create_device = [create = std::move(vulkan_hooks.create_device)](
                                   VkPhysicalDevice physical, const VkDeviceCreateInfo& info, VkDevice* out) {
    const VkResult result = create(physical, info, out);
    if (result == VK_SUCCESS) g_xr_device.store(*out);
    return result;
  };
  graphics::SetVulkanCreateHooks(std::move(vulkan_hooks));
  metal::SetDeviceCreatedHook(StartSession);
  std::fprintf(stderr, "[vr] playing in the headset through %s\n", g_headset->runtime_name().c_str());
  return true;
}

std::string AddVrFlags(std::string_view json, bool spatial_toolbar) {
  nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
  if (!flags.is_object()) return std::string(json);
  for (const auto& [name, value] : kSessionFlags) {
    if (!flags.contains(name)) flags[name] = value;
  }
  nlohmann::json policy = nlohmann::json::object();
  if (const auto set = flags.find(kAppPolicy); set != flags.end() && set->is_string()) {
    nlohmann::json parsed = nlohmann::json::parse(set->get<std::string>(), nullptr, false);
    if (parsed.is_object()) policy = std::move(parsed);
  }
  policy["ThrottleFramerate"] = false;
  policy["FlyoutSidePanelEnabled"] = false;
  for (const char* key : {"MorePageContent", "MorePageContent2"}) {
    if (!policy.contains(key)) policy[key] = nlohmann::json::parse(kMorePage);
  }
  flags[kAppPolicy] = policy.dump();
  if (spatial_toolbar) {
    for (const char* name : kToolbarFlags) {
      if (!flags.contains(name)) flags[name] = "True";
    }
  }
  return flags.dump();
}

}
