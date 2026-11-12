// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "window/window.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>

#include "nightcap/graphics/present_mode_policy.h"
#include "nightcap/platform/application.h"
#include "nightcap/platform/display_refresh.h"
#include "nightcap/platform/events.h"
#include "nightcap/runtime/memory_limit.h"
#include "window/creation_policy.h"
#include "window/host_surface_commit_gate.h"
#include "window/input_pump_pacer.h"
#include "window/right_drag_motion_trace.h"
#include "window/state_store.h"

namespace nightcap::window {

namespace {

struct WindowState {
  std::atomic<SDL_Window*> sdl_window{nullptr};
  std::string title = "Roblox";
  int width = 1280;
  int height = 720;
  bool initialised = false;
  bool quit_requested = false;
  // Written on the main thread. The render thread reads it to decide whether
  // to ask for the window to be shown.
  std::atomic<bool> visible{false};
  bool show_requested = false;
  bool input_test_sequence_queued = false;
  bool fullscreen_readiness_requested = false;
  bool fullscreen_readiness_return_requested = false;
  int fullscreen_readiness_present_baseline = 0;
  bool state_persistence_active = false;
  bool state_persistence_dirty = false;
  uint64_t state_persistence_change_ticks_ns = 0;
  PersistedWindowState persisted_window;
};

WindowState g_state;
std::set<std::uint32_t> g_windows;
std::atomic<int> g_real_swap_count{0};
// Set by the render thread at its first frame; the main thread shows the
// window, because SDL window calls belong to the main thread.
std::atomic<bool> g_show_window_requested{false};
std::atomic<uint64_t> g_first_present_ticks_ns{0};
PresentLifecycleGate g_present_lifecycle;
PlatformEventObserverGate g_platform_event_observer;
std::unique_ptr<SdlTextInputBackend> g_text_input_backend;
std::unique_ptr<WindowTextInputOwner> g_text_input_owner;
std::unique_ptr<SdlPointerCaptureBackend> g_pointer_capture_backend;
// The owner is created and destroyed on the SDL thread, but the client's
// render thread reaches it to publish cursors. The mutex guards the pointer
// only; a caller off the SDL thread holds a strong reference for its call.
std::mutex g_pointer_capture_owner_mutex;
std::shared_ptr<WindowPointerCaptureOwner> g_pointer_capture_owner;
std::filesystem::path g_window_state_path;

SDL_Window* GameSdlWindow() { return g_state.sdl_window.load(std::memory_order_acquire); }

// Keeps the owner alive past a concurrent Shutdown on the SDL thread.
std::shared_ptr<WindowPointerCaptureOwner> SharedPointerCaptureOwner() {
  std::lock_guard<std::mutex> lock(g_pointer_capture_owner_mutex);
  return g_pointer_capture_owner;
}

// Drops the reference under the lock and destroys the owner outside it, so a
// concurrent caller finishing its call cannot block the lock.
void ResetPointerCaptureOwner() {
  std::shared_ptr<WindowPointerCaptureOwner> owner;
  {
    std::lock_guard<std::mutex> lock(g_pointer_capture_owner_mutex);
    owner.swap(g_pointer_capture_owner);
  }
}

WindowStartupPresentationPlan RestoredWindowPresentationPlan() {
  if (!g_state.state_persistence_active) {
    return {};
  }
  return PlanWindowStartupPresentation(g_state.persisted_window);
}

// Floors the live window at the size a restored geometry already has to clear.
void ApplyMinimumWindowSize(SDL_Window* window) {
  if (window == nullptr) {
    return;
  }
  if (!SDL_SetWindowMinimumSize(window, kMinimumWindowWidth,
                                kMinimumWindowHeight)) {
    std::fprintf(stderr, "  [window] SDL minimum size rejected: %s\n",
                 SDL_GetError());
  }
}

void ApplyRestoredWindowMaximization(
    SDL_Window* window, const WindowStartupPresentationPlan& plan) {
  if (window == nullptr || !plan.maximize_after_constraints) {
    return;
  }
  if (!SDL_MaximizeWindow(window)) {
    std::fprintf(stderr, "  [window-state] SDL maximize restore failed: %s\n",
                 SDL_GetError());
  }
}

void ApplyWindowIcon(SDL_Window* window) {
  const Status status = platform::ApplySdlWindowIcon(window);
  if (!status.ok()) {
    std::fprintf(stderr, "  [window] SDL window icon unavailable: %s\n",
                 status.message().c_str());
  }
}

bool TraceFlagEnabled(const char* name) {
  const char* value = std::getenv(name);
  return value != nullptr && value[0] != '\0' && std::strcmp(value, "0") != 0;
}

bool WindowTraceEnabled() {
  static const bool enabled = TraceFlagEnabled("NIGHTCAP_WINDOW_TRACE") ||
                              TraceFlagEnabled("NIGHTCAP_TRACE_ALL") ||
                              TraceFlagEnabled("NIGHTCAP_FULL_TRACE");
  return enabled;
}

bool SdlEventTraceEnabled() {
  static const bool enabled = TraceFlagEnabled("NIGHTCAP_SDL_EVENT_TRACE") ||
                              TraceFlagEnabled("NIGHTCAP_TRACE_ALL") ||
                              TraceFlagEnabled("NIGHTCAP_FULL_TRACE");
  return enabled;
}

const char* GetEnvNonEmpty(const char* name) {
  if (name == nullptr) {
    return nullptr;
  }
  const char* raw = std::getenv(name);
  return raw != nullptr && raw[0] != '\0' ? raw : nullptr;
}

bool IsEnabledEnv(const char* name) {
  const char* value = GetEnvNonEmpty(name);
  return value != nullptr && std::strcmp(value, "0") != 0;
}

bool IsDisabledEnv(const char* name) {
  const char* value = GetEnvNonEmpty(name);
  return value != nullptr &&
         (std::strcmp(value, "0") == 0 || std::strcmp(value, "false") == 0 ||
          std::strcmp(value, "FALSE") == 0);
}

bool WindowStatePersistenceSuppressed() {
  return IsEnabledEnv("NIGHTCAP_FULLSCREEN_READINESS") ||
         IsEnabledEnv("NIGHTCAP_INPUT_READINESS") ||
         IsEnabledEnv("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS");
}

bool IsWaylandVideoDriver() {
  const char* driver = SDL_GetCurrentVideoDriver();
  return driver != nullptr && std::strcmp(driver, "wayland") == 0;
}

bool StringEquals(const char* value, const char* expected) {
  return value != nullptr && expected != nullptr &&
         std::strcmp(value, expected) == 0;
}

// Internal quits reach the client as a session QuitEvent, like the user's.
void RequestQuit() {
  if (g_state.quit_requested) {
    return;
  }
  g_state.quit_requested = true;
  SDL_Event quit{};
  quit.type = SDL_EVENT_QUIT;
  if (!SDL_PushEvent(&quit)) {
    std::fprintf(stderr, "  [window] cannot queue quit: %s\n", SDL_GetError());
  }
}

bool SavedPositionIntersectsDisplay(const PersistedWindowState& state) {
  if (!state.has_position) {
    return false;
  }
  int display_count = 0;
  SDL_DisplayID* displays = SDL_GetDisplays(&display_count);
  if (displays == nullptr || display_count <= 0) {
    SDL_free(displays);
    return false;
  }
  const SDL_Rect saved = {state.x, state.y, state.width, state.height};
  bool visible = false;
  for (int index = 0; index < display_count && !visible; ++index) {
    SDL_Rect bounds{};
    SDL_Rect intersection{};
    visible = SDL_GetDisplayBounds(displays[index], &bounds) &&
              SDL_GetRectIntersection(&saved, &bounds, &intersection) &&
              intersection.w >= 64 && intersection.h >= 64;
  }
  SDL_free(displays);
  return visible;
}

void ApplyRestoredWindowPosition(SDL_Window* window) {
  if (window == nullptr || !g_state.persisted_window.has_position ||
      IsWaylandVideoDriver()) {
    return;
  }
  if (!SavedPositionIntersectsDisplay(g_state.persisted_window)) {
    std::fprintf(stderr,
                 "  [window-state] saved position is outside active "
                 "displays; using compositor placement\n");
    return;
  }
  if (!SDL_SetWindowPosition(window, g_state.persisted_window.x,
                             g_state.persisted_window.y)) {
    std::fprintf(stderr, "  [window-state] SDL position restore failed: %s\n",
                 SDL_GetError());
  }
}

void CaptureWindowState() {
  SDL_Window* window = GameSdlWindow();
  if (!g_state.state_persistence_active || window == nullptr) {
    return;
  }
  const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
  g_state.persisted_window.fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
  g_state.persisted_window.maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
  if (g_state.persisted_window.fullscreen ||
      g_state.persisted_window.maximized) {
    return;
  }
  int width = 0;
  int height = 0;
  if (SDL_GetWindowSize(window, &width, &height) &&
      width >= kMinimumWindowWidth && height >= kMinimumWindowHeight) {
    g_state.persisted_window.width = width;
    g_state.persisted_window.height = height;
  }
  if (!IsWaylandVideoDriver()) {
    int x = 0;
    int y = 0;
    if (SDL_GetWindowPosition(window, &x, &y)) {
      g_state.persisted_window.x = x;
      g_state.persisted_window.y = y;
      g_state.persisted_window.has_position = true;
    }
  }
}

bool PersistWindowState() {
  if (!g_state.state_persistence_active || g_window_state_path.empty()) {
    return true;
  }
  CaptureWindowState();
  const Status status =
      StoreWindowState(g_window_state_path, g_state.persisted_window);
  if (!status.ok()) {
    std::fprintf(stderr, "  [window-state] save failed: %s\n",
                 status.message().c_str());
    return false;
  }
  g_state.state_persistence_dirty = false;
  return true;
}

void MarkWindowStateDirty(bool flush_immediately) {
  if (!g_state.state_persistence_active) {
    return;
  }
  g_state.state_persistence_dirty = true;
  g_state.state_persistence_change_ticks_ns = SDL_GetTicksNS();
  if (flush_immediately) {
    (void)PersistWindowState();
  }
}

void MaybePersistWindowState() {
  constexpr uint64_t kSaveQuietPeriodNs = 250000000ULL;
  if (!g_state.state_persistence_dirty ||
      SDL_GetTicksNS() - g_state.state_persistence_change_ticks_ns <
          kSaveQuietPeriodNs) {
    return;
  }
  (void)PersistWindowState();
}

bool ShouldShowWindowImmediately() {
  if (IsEnabledEnv("NIGHTCAP_HIDE_WINDOW_UNTIL_FIRST_SWAP")) {
    return false;
  }
  return IsEnabledEnv("NIGHTCAP_DEBUG_SHOW_WINDOW_BEFORE_FRAME");
}

void ShowGameWindowNow(const char* why) {
  SDL_Window* window = GameSdlWindow();
  if (window == nullptr || g_state.visible) {
    return;
  }
  HostSurfaceCommitGate::MainThreadScope commit_scope(
      ProcessHostSurfaceCommitGate());
  SDL_ShowWindow(window);
  SDL_RaiseWindow(window);
  g_state.visible = true;
  std::fprintf(stderr, "  [window] shown %s\n", why);
}

// Render thread. Asks the main thread to show the window after a frame.
void ShowIfHidden() {
  if (!g_state.initialised || GameSdlWindow() == nullptr || g_state.visible ||
      IsDisabledEnv("NIGHTCAP_SHOW_WINDOW_ON_FIRST_SWAP")) {
    return;
  }
  g_show_window_requested.store(true, std::memory_order_release);
}

// Main thread only. Shows the window once a frame has asked for it.
void ApplyShowWindowRequest() {
  if (!g_show_window_requested.load(std::memory_order_acquire) ||
      GameSdlWindow() == nullptr) {
    return;  // Without a window the request stays for the next pump.
  }
  g_show_window_requested.store(false, std::memory_order_relaxed);
  if (g_state.show_requested) {
    ShowGameWindowNow("on first Roblox frame");
  }
}

void ActivateGameWindowOwners(SDL_Window* window) {
  const platform::DisplayRefreshCapabilities refresh =
      platform::QuerySdlDisplayRefreshCapabilities(window);
  if (refresh.valid()) {
    std::fprintf(stderr,
                 "  [window] display refresh current=%.3f Hz modes=%zu\n",
                 static_cast<double>(refresh.current_hz),
                 refresh.supported_hz.size());
  } else {
    std::fprintf(stderr, "  [window] display refresh unavailable\n");
  }
  g_text_input_backend = std::make_unique<SdlTextInputBackend>(window);
  g_text_input_owner =
      std::make_unique<WindowTextInputOwner>(g_text_input_backend.get());
  g_pointer_capture_backend =
      std::make_unique<SdlPointerCaptureBackend>(window);
  {
    std::lock_guard<std::mutex> lock(g_pointer_capture_owner_mutex);
    g_pointer_capture_owner = std::make_shared<WindowPointerCaptureOwner>(
        g_pointer_capture_backend.get(),
        [] {
          return static_cast<std::uint64_t>(
              g_real_swap_count.load(std::memory_order_relaxed));
        },
        // SDL's clock, so releases compare with event timestamps.
        [] { return static_cast<std::uint64_t>(SDL_GetTicks()); });
  }
}

void ReleaseGameWindowOwners() {
  if (g_text_input_owner != nullptr) {
    g_text_input_owner->Shutdown();
  }
  if (g_pointer_capture_owner != nullptr &&
      !g_pointer_capture_owner->Shutdown()) {
    std::fprintf(stderr, "  [input] SDL pointer capture shutdown failed\n");
  }
  ResetPointerCaptureOwner();
  g_pointer_capture_backend.reset();
  g_text_input_owner.reset();
  g_text_input_backend.reset();
}

// Once a minute, so a log from a long session shows what grows over hours.
constexpr std::uint64_t kProcessSampleIntervalNs = 60'000'000'000ULL;
std::atomic<std::uint64_t> g_next_process_sample_ns{0};

void MaybeLogProcessSample(std::uint64_t now_ns) {
  std::uint64_t due = g_next_process_sample_ns.load(std::memory_order_relaxed);
  if (now_ns < due ||
      !g_next_process_sample_ns.compare_exchange_strong(
          due, now_ns + kProcessSampleIntervalNs, std::memory_order_relaxed)) {
    return;
  }
  const runtime::ProcessMemoryUsage usage = runtime::ReadCurrentProcessMemory();
  if (!usage.valid) {
    return;
  }
  std::fprintf(stderr,
               "  [perf] process rss_mib=%llu swap_mib=%llu threads=%llu "
               "fds=%d\n",
               static_cast<unsigned long long>(usage.resident_bytes >> 20),
               static_cast<unsigned long long>(usage.swap_bytes >> 20),
               static_cast<unsigned long long>(usage.threads),
               runtime::CountOpenFileDescriptors());
}

void RecordFirstPresentTime(int present_count) {
  if (present_count != 1) {
    return;
  }
  g_first_present_ticks_ns.store(SDL_GetTicksNS(), std::memory_order_release);
}

}  // namespace

Status ConfigureWindowStatePersistence(const std::filesystem::path& path) {
  if (g_state.initialised) {
    return Status::Error(
        StatusCode::kFailedPrecondition,
        "window state persistence must be configured before Init");
  }
  if (!path.is_absolute()) {
    return Status::Error(StatusCode::kInvalidArgument,
                         "window state path must be absolute");
  }
  g_window_state_path = path.lexically_normal();
  return Status::Ok();
}

bool Init(int width, int height, const char* title) {
  if (g_state.initialised) {
    return true;
  }
  const int requested_width = width;
  const int requested_height = height;

  const Status metadata_status = platform::ConfigureSdlApplicationMetadata();
  if (!metadata_status.ok()) {
    std::fprintf(stderr, "  [window] SDL application metadata failed: %s\n",
                 metadata_status.message().c_str());
    return false;
  }

  g_state.state_persistence_active =
      !g_window_state_path.empty() && !WindowStatePersistenceSuppressed();
  g_state.state_persistence_dirty = false;
  g_state.state_persistence_change_ticks_ns = 0;
  g_state.persisted_window = {};
  g_state.persisted_window.width = width;
  g_state.persisted_window.height = height;
  g_state.persisted_window.configured_width = requested_width;
  g_state.persisted_window.configured_height = requested_height;
  g_state.persisted_window.has_configured_size = true;
  if (g_state.state_persistence_active) {
    const WindowStateLoadResult restored = LoadWindowState(g_window_state_path);
    if (!restored) {
      std::fprintf(stderr, "  [window-state] restore ignored: %s\n",
                   restored.status.message().c_str());
    } else if (restored.found) {
      g_state.persisted_window = restored.state;
      g_state.persisted_window.configured_width = requested_width;
      g_state.persisted_window.configured_height = requested_height;
      g_state.persisted_window.has_configured_size = true;
      if (RestoredSizeApplies(restored.state, requested_width,
                              requested_height)) {
        width = restored.state.width;
        height = restored.state.height;
        std::fprintf(stderr,
                     "  [window-state] restored logical=%dx%d fullscreen=%d "
                     "maximized=%d position=%s\n",
                     width, height, restored.state.fullscreen ? 1 : 0,
                     restored.state.maximized ? 1 : 0,
                     restored.state.has_position ? "saved" : "compositor");
      } else {
        g_state.persisted_window.width = width;
        g_state.persisted_window.height = height;
        std::fprintf(stderr,
                     "  [window-state] configured logical=%dx%d replaces "
                     "saved=%dx%d fullscreen=%d maximized=%d position=%s\n",
                     width, height, restored.state.width,
                     restored.state.height,
                     restored.state.fullscreen ? 1 : 0,
                     restored.state.maximized ? 1 : 0,
                     restored.state.has_position ? "saved" : "compositor");
      }
    }
  }
  g_state.width = width;
  g_state.height = height;
  g_state.title = title != nullptr && title[0] != '\0' ? title : "Roblox";
  g_state.quit_requested = false;
  g_state.show_requested = false;
  g_state.input_test_sequence_queued = false;
  g_state.fullscreen_readiness_requested = false;
  g_state.fullscreen_readiness_return_requested = false;
  g_state.fullscreen_readiness_present_baseline = 0;
  g_real_swap_count.store(0, std::memory_order_relaxed);

  if (WindowTraceEnabled()) {
    std::fprintf(stderr,
                 "  [window] Init requested width=%d height=%d title=%s\n",
                 width, height, g_state.title.c_str());
  }

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
    std::fprintf(stderr, "  [window] SDL_Init failed: %s\n", SDL_GetError());
    return false;
  }
  if (WindowTraceEnabled()) {
    std::fprintf(stderr,
                 "  [window] SDL_Init(SDL_INIT_VIDEO) succeeded (video=%s)\n",
                 SDL_GetCurrentVideoDriver());
  }

  SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  // SDL unloads GL with its last GL window; this reference keeps the driver
  // mapped for the client's GL calls after its window closes.
  if (!SDL_GL_LoadLibrary(nullptr)) {
    std::fprintf(stderr, "  [window] SDL_GL_LoadLibrary failed: %s\n",
                 SDL_GetError());
  }

  g_state.initialised = true;
  if (!g_present_lifecycle.Activate()) {
    std::fprintf(stderr, "  [window] host present lifecycle is already active\n");
    Shutdown();
    return false;
  }
  if (!g_platform_event_observer.Activate()) {
    std::fprintf(stderr, "  [window] platform event observer is already active\n");
    Shutdown();
    return false;
  }
  std::fprintf(stderr,
               "  [input] SDL event pump target=%llu Hz raw-motion, no "
               "smoothing\n",
               static_cast<unsigned long long>(kProductionInputPumpHz));
  return true;
}

std::uint32_t CreateWindow(const WindowOptions& options) {
  if (!g_state.initialised) {
    return 0;
  }
  const bool game = !options.scratch && GameSdlWindow() == nullptr;
  const WindowStartupPresentationPlan presentation =
      game ? RestoredWindowPresentationPlan() : WindowStartupPresentationPlan{};
  // Every window starts hidden: the game window until its first frame, the
  // others until the client orders them front.
  SDL_WindowFlags window_flags = ApplyHighPixelDensityWindowFlag(
      SDL_WINDOW_HIDDEN, IsEnabledEnv("NIGHTCAP_WIN_HIGH_DPI"));
  if (options.surface == Surface::kOpenGl) {
    window_flags |= SDL_WINDOW_OPENGL;
  } else if (options.surface == Surface::kVulkan) {
    window_flags |= SDL_WINDOW_VULKAN;
  }
  if (options.resizable || game) {
    window_flags |= SDL_WINDOW_RESIZABLE;
  }
  if (options.borderless && !game) {
    window_flags |= SDL_WINDOW_BORDERLESS;
  }
  if (presentation.fullscreen_at_creation) {
    window_flags |= SDL_WINDOW_FULLSCREEN;
  }
  const int width = game ? g_state.width : options.width;
  const int height = game ? g_state.height : options.height;
  const char* title = game ? g_state.title.c_str() : options.title.c_str();

  SDL_Window* window = SDL_CreateWindow(title, width, height, window_flags);
  if (window == nullptr && options.surface == Surface::kOpenGl) {
    std::fprintf(stderr, "  [window] SDL_CreateWindow failed: %s\n",
                 SDL_GetError());
    window = SDL_CreateWindow(title, width, height,
                              window_flags & ~SDL_WINDOW_OPENGL);
  }
  if (window == nullptr) {
    std::fprintf(stderr, "  [window] SDL_CreateWindow failed: %s\n",
                 SDL_GetError());
    return 0;
  }
  const std::uint32_t id = SDL_GetWindowID(window);
  g_windows.insert(id);
  ApplyWindowIcon(window);
  if (!game) {
    if (!options.scratch) {
      SDL_SetWindowPosition(window, options.x, options.y);
    }
    return id;
  }

  ApplyMinimumWindowSize(window);
  if (g_state.persisted_window.has_position) {
    ApplyRestoredWindowPosition(window);
  } else {
    SDL_SetWindowPosition(window, options.x, options.y);
  }
  ApplyRestoredWindowMaximization(window, presentation);
  std::fprintf(stderr, "  [window] SDL3 window created (%dx%d)\n", width,
               height);
  g_state.sdl_window.store(window, std::memory_order_release);
  g_state.visible = false;
  ActivateGameWindowOwners(window);
  std::fprintf(stderr, "  [window] hidden until first Roblox frame\n");
  return id;
}

SDL_Window* FindWindow(std::uint32_t window) {
  return window != 0 && g_windows.count(window) != 0
             ? SDL_GetWindowFromID(window)
             : nullptr;
}

std::uint32_t GameWindow() {
  SDL_Window* window = GameSdlWindow();
  return window != nullptr ? SDL_GetWindowID(window) : 0;
}

void DestroyWindow(std::uint32_t window) {
  SDL_Window* sdl_window = FindWindow(window);
  if (sdl_window == nullptr) {
    return;
  }
  if (sdl_window == GameSdlWindow()) {
    (void)PersistWindowState();
    g_state.state_persistence_active = false;
    ReleaseGameWindowOwners();
    {
      // Held by a present in flight, which finishes before the window goes.
      const auto present_scope = g_present_lifecycle.EnterPresent();
      g_state.sdl_window.store(nullptr, std::memory_order_release);
    }
    g_state.visible = false;
    g_state.show_requested = false;
  }
  g_windows.erase(window);
  SDL_DestroyWindow(sdl_window);
}

void ShowWindow(std::uint32_t window, bool visible) {
  SDL_Window* sdl_window = FindWindow(window);
  if (sdl_window == nullptr) {
    return;
  }
  if (sdl_window != GameSdlWindow()) {
    if (visible) {
      SDL_ShowWindow(sdl_window);
    } else {
      SDL_HideWindow(sdl_window);
    }
    return;
  }
  g_state.show_requested = visible;
  if (!visible) {
    if (g_state.visible) {
      // Hiding can change the window flags, so save the state first.
      (void)PersistWindowState();
      SDL_HideWindow(sdl_window);
      g_state.visible = false;
    }
    return;
  }
  if (HasPresentedFrame()) {
    ShowGameWindowNow("after its first Roblox frame");
  } else if (ShouldShowWindowImmediately()) {
    ShowGameWindowNow("before its first frame");
  }
}

namespace {

bool RequestFullscreenState(bool fullscreen, const char* reason) {
  SDL_Window* window = GameSdlWindow();
  if (window == nullptr) {
    return false;
  }
  const bool current_fullscreen =
      (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
  if (current_fullscreen != fullscreen) {
    // Save the restore rectangle before SDL replaces it with monitor bounds.
    CaptureWindowState();
    HostSurfaceCommitGate::MainThreadScope commit_scope(
        ProcessHostSurfaceCommitGate());
    if (!SDL_SetWindowFullscreen(window, fullscreen)) {
      std::fprintf(stderr, "  [fullscreen] SDL request failed: %s\n",
                   SDL_GetError());
      return false;
    }
    std::fprintf(stderr, "  [fullscreen] %s requested state=%s\n",
                 reason != nullptr ? reason : "toggle",
                 fullscreen ? "fullscreen" : "windowed");
  }
  if (g_state.state_persistence_active) {
    g_state.persisted_window.fullscreen = fullscreen;
    g_state.state_persistence_dirty = true;
    g_state.state_persistence_change_ticks_ns = SDL_GetTicksNS();
    const Status store_status =
        StoreWindowState(g_window_state_path, g_state.persisted_window);
    if (!store_status.ok()) {
      std::fprintf(stderr, "  [window-state] fullscreen save failed: %s\n",
                   store_status.message().c_str());
    } else {
      g_state.state_persistence_dirty = false;
    }
  }
  return true;
}

bool RequestFullscreenToggle(const char* reason) {
  SDL_Window* window = GameSdlWindow();
  if (window == nullptr) {
    return false;
  }
  const bool fullscreen =
      (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
  return RequestFullscreenState(!fullscreen, reason);
}

}  // namespace

bool SetFullscreen(std::uint32_t window, bool fullscreen) {
  SDL_Window* sdl_window = FindWindow(window);
  if (sdl_window == nullptr) {
    return false;
  }
  if (sdl_window == GameSdlWindow()) {
    return RequestFullscreenState(fullscreen, "Roblox");
  }
  return SDL_SetWindowFullscreen(sdl_window, fullscreen);
}

bool IsInitialised() { return g_state.initialised; }
bool HasPresentedFrame() { return g_real_swap_count.load() > 0; }

std::uint64_t PresentedFrameCount() {
  return static_cast<std::uint64_t>(
      g_real_swap_count.load(std::memory_order_relaxed));
}

bool SetPlatformEventObserver(PlatformEventObserver observer, void* context) {
  return g_platform_event_observer.Register(observer, context);
}
void ClearPlatformEventObserver() { g_platform_event_observer.Clear(); }

bool SetMouseLockQueryCallback(MouseLockQueryCallback callback, void* context) {
  const std::shared_ptr<WindowPointerCaptureOwner> owner =
      SharedPointerCaptureOwner();
  return owner != nullptr && owner->RegisterQuery(callback, context);
}

void PublishRobloxCursor(CursorShape shape, CursorImagePtr image) {
  const std::shared_ptr<WindowPointerCaptureOwner> owner =
      SharedPointerCaptureOwner();
  if (owner != nullptr) {
    owner->PublishRobloxCursor(shape, std::move(image));
  }
}

void ClearMouseLockQueryCallback() {
  const std::shared_ptr<WindowPointerCaptureOwner> owner =
      SharedPointerCaptureOwner();
  if (owner != nullptr) {
    owner->ClearQuery();
  }
}
void SetWindowTextInputOwnerEnabled(bool enabled) {
  if (g_text_input_owner != nullptr) {
    g_text_input_owner->SetEnabled(enabled);
  }
}
bool RequestShowTextInput(uint64_t generation, const TextInputArea& area,
                          const TextInputOptions& options) {
  return g_text_input_owner != nullptr &&
         g_text_input_owner->RequestShowTextInput(generation, area, options);
}
bool RequestHideTextInput(uint64_t generation) {
  return g_text_input_owner != nullptr &&
         g_text_input_owner->RequestHideTextInput(generation);
}

void* CreateGlContext(std::uint32_t window, int major, int minor) {
  SDL_Window* sdl_window = FindWindow(window);
  if (sdl_window == nullptr) {
    return nullptr;
  }
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                      SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
  SDL_GLContext context = SDL_GL_CreateContext(sdl_window);
  if (context == nullptr) {
    std::fprintf(stderr,
                 "  [window] OpenGL %d.%d core context required; "
                 "SDL_GL_CreateContext failed: %s\n",
                 major, minor, SDL_GetError());
    return nullptr;
  }
  int context_major = 0;
  int context_minor = 0;
  if (SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &context_major) &&
      SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &context_minor)) {
    std::fprintf(stderr, "  [window] OpenGL context version=%d.%d\n",
                 context_major, context_minor);
  }
  return context;
}

void DestroyGlContext(void* context) {
  if (context != nullptr) {
    SDL_GL_DestroyContext(static_cast<SDL_GLContext>(context));
  }
}

bool MakeCurrent(std::uint32_t window, void* context) {
  if (!g_state.initialised) {
    return false;
  }
  SDL_Window* sdl_window = context != nullptr ? FindWindow(window) : nullptr;
  if (context != nullptr && sdl_window == nullptr) {
    return false;
  }
  if (!SDL_GL_MakeCurrent(sdl_window, static_cast<SDL_GLContext>(context))) {
    std::fprintf(stderr, "  [window] SDL_GL_MakeCurrent failed: %s\n",
                 SDL_GetError());
    return false;
  }
  return true;
}

void* GetGLProcAddress(const char* name) {
  if (!g_state.initialised || name == nullptr || name[0] == '\0') {
    return nullptr;
  }
  return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name));
}

bool SetSwapInterval(int interval) {
  const auto policy = graphics::CachedPresentModePolicy();
  // Only an explicit present_mode overrides the interval the client asks for.
  const bool explicit_mode = graphics::ExplicitPresentMode(policy).has_value();
  const int requested =
      explicit_mode ? graphics::ResolveSwapInterval(policy, interval)
                    : interval;
  int applied = requested;
  if (!SDL_GL_SetSwapInterval(applied)) {
    if (applied == 1 || !SDL_GL_SetSwapInterval(1)) {
      std::fprintf(stderr, "  [window] SDL_GL_SetSwapInterval(%d) failed: %s\n",
                   applied, SDL_GetError());
      return false;
    }
    applied = 1;
  }
  static std::atomic<bool> logged{false};
  if (explicit_mode && !logged.exchange(true, std::memory_order_relaxed)) {
    std::fprintf(stderr, "  [window] present_mode=%s swap_interval=%d%s\n",
                 graphics::PresentModePolicyName(policy), applied,
                 policy == graphics::PresentModePolicy::kMailbox
                     ? " (OpenGL has no mailbox selection; using FIFO)"
                     : applied != requested ? " (driver fallback)" : "");
  }
  return true;
}

namespace {

bool Present(std::uint32_t window, bool swap_gl) {
  auto present_scope = g_present_lifecycle.EnterPresent();
  if (!present_scope) {
    return false;
  }
  SDL_Window* sdl_window =
      g_state.initialised && window != 0 ? SDL_GetWindowFromID(window) : nullptr;
  if (sdl_window == nullptr) {
    if (WindowTraceEnabled()) {
      std::fprintf(stderr,
                   "  [window] SwapBuffers skipped (initialised=%d window=%u)\n",
                   g_state.initialised ? 1 : 0, window);
    }
    return false;
  }

  if (swap_gl && !SDL_GL_SwapWindow(sdl_window)) {
    std::fprintf(stderr, "  [window] SDL_GL_SwapWindow failed: %s\n",
                 SDL_GetError());
    return false;
  }
  if (sdl_window != GameSdlWindow()) {
    return true;
  }

  const int swap_count =
      g_real_swap_count.fetch_add(1, std::memory_order_relaxed) + 1;
  const uint64_t now_ticks_ns = SDL_GetTicksNS();
  RecordFirstPresentTime(swap_count);
  present_scope.NotifyObserver(static_cast<uint64_t>(swap_count));
  ShowIfHidden();
  if (swap_count == 1) {
    std::fprintf(stderr, "  [window] first Roblox frame presented\n");
  }
  if (swap_count == 1 || swap_count % 240 == 0) {
    std::fprintf(stderr, "  [perf] present_sample frame=%d monotonic_ns=%llu\n",
                 swap_count, static_cast<unsigned long long>(now_ticks_ns));
    MaybeLogProcessSample(now_ticks_ns);
  }
  if (WindowTraceEnabled() && (swap_count <= 20 || swap_count % 60 == 0)) {
    std::fprintf(stderr, "  [window] SwapBuffers #%d window=%p\n", swap_count,
                 static_cast<void*>(sdl_window));
  }
  return true;
}

}  // namespace

bool SwapBuffers(std::uint32_t window) { return Present(window, true); }

bool NotePresented(std::uint32_t window) { return Present(window, false); }

bool SetPresentObserver(PresentObserver observer, void* context) {
  return g_present_lifecycle.Register(observer, context);
}

void ClearPresentObserver() { g_present_lifecycle.Clear(); }

namespace {

bool ShouldIgnoreCloseRequest() {
  const char* explicit_ignore = std::getenv("NIGHTCAP_IGNORE_WINDOW_CLOSE");
  if (explicit_ignore && explicit_ignore[0] != '\0' &&
      std::strcmp(explicit_ignore, "0") != 0) {
    return true;
  }
  const char* keepalive_ms = std::getenv("NIGHTCAP_KEEPALIVE_MS");
  return keepalive_ms && keepalive_ms[0] != '\0' &&
         std::strcmp(keepalive_ms, "0") != 0;
}

void MaybeQueueInputReadinessSequence() {
  static const bool enabled =
      StringEquals(GetEnvNonEmpty("NIGHTCAP_INPUT_TEST_CLICK"), "1");
  SDL_Window* window = GameSdlWindow();
  if (!enabled || g_state.input_test_sequence_queued ||
      !HasPresentedFrame() || !g_platform_event_observer.HasObserver() ||
      window == nullptr) {
    return;
  }

  int logical_width = 0;
  int logical_height = 0;
  if (!SDL_GetWindowSize(window, &logical_width, &logical_height) ||
      logical_width <= 0 || logical_height <= 0) {
    return;
  }
  const float x = static_cast<float>(logical_width) * 0.5f;
  const float y = static_cast<float>(logical_height) * 0.5f;
  const SDL_WindowID window_id = SDL_GetWindowID(window);

  SDL_Event focus{};
  focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
  focus.window.windowID = window_id;
  // An opt-in readiness click may need a synthetic focus event.
  const bool needs_focus =
      (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) == 0;

  SDL_Event motion{};
  motion.type = SDL_EVENT_MOUSE_MOTION;
  motion.motion.windowID = window_id;
  motion.motion.x = x;
  motion.motion.y = y;

  SDL_Event down{};
  down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  down.button.windowID = window_id;
  down.button.button = SDL_BUTTON_LEFT;
  down.button.down = true;
  down.button.clicks = 1;
  down.button.x = x;
  down.button.y = y;

  SDL_Event up = down;
  up.type = SDL_EVENT_MOUSE_BUTTON_UP;
  up.button.down = false;

  g_state.input_test_sequence_queued = true;
  if ((needs_focus && !SDL_PushEvent(&focus)) || !SDL_PushEvent(&motion) ||
      !SDL_PushEvent(&down) || !SDL_PushEvent(&up)) {
    std::fprintf(stderr,
                 "  [input] failed to queue SDL readiness pointer sequence: "
                 "%s\n",
                 SDL_GetError());
    return;
  }
  std::fprintf(stderr, "  [input] SDL readiness pointer sequence queued\n");
}

bool FullscreenShortcutEnabled() {
  static const bool enabled = [] {
    const char* value = GetEnvNonEmpty("NIGHTCAP_F11_FULLSCREEN");
    return value == nullptr || !StringEquals(value, "0");
  }();
  return enabled;
}

bool HandleFullscreenShortcut(const SDL_Event& event) {
  if (!FullscreenShortcutEnabled() ||
      (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) ||
      event.key.scancode != SDL_SCANCODE_F11) {
    return false;
  }
  if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
    (void)RequestFullscreenToggle("F11");
  }
  // The host owns both halves of this shortcut. Forwarding only the release
  // would leave the client's key state inconsistent.
  return true;
}

void MaybeRequestFullscreenReadiness() {
  static const char* const mode =
      GetEnvNonEmpty("NIGHTCAP_FULLSCREEN_READINESS");
  static const bool single_transition = StringEquals(mode, "1");
  static const bool round_trip = StringEquals(mode, "roundtrip");
  if ((!single_transition && !round_trip) || !HasPresentedFrame()) {
    return;
  }
  const int present_count = g_real_swap_count.load(std::memory_order_acquire);
  if (!g_state.fullscreen_readiness_requested) {
    g_state.fullscreen_readiness_requested = true;
    g_state.fullscreen_readiness_present_baseline = present_count;
    if (!RequestFullscreenToggle("readiness")) {
      RequestQuit();
    }
    return;
  }
  constexpr int kRoundTripStablePresents = 60;
  SDL_Window* window = GameSdlWindow();
  const bool currently_fullscreen =
      window != nullptr &&
      (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
  if (!round_trip || g_state.fullscreen_readiness_return_requested ||
      !currently_fullscreen ||
      present_count - g_state.fullscreen_readiness_present_baseline <
          kRoundTripStablePresents) {
    return;
  }
  g_state.fullscreen_readiness_return_requested = true;
  if (!RequestFullscreenToggle("readiness-return")) {
    RequestQuit();
  }
}

void NotifyPointerRecenter() {
  SDL_Window* window = GameSdlWindow();
  if (g_pointer_capture_owner == nullptr || window == nullptr ||
      !g_pointer_capture_owner->TakePointerRecenter()) {
    return;
  }
  int width = 0;
  int height = 0;
  if (!SDL_GetWindowSize(window, &width, &height) || width <= 0 ||
      height <= 0) {
    return;
  }
  platform::MouseMotionEvent motion;
  motion.x = static_cast<float>(width) * 0.5f;
  motion.y = static_cast<float>(height) * 0.5f;
  motion.buttons =
      static_cast<std::uint32_t>(SDL_GetMouseState(nullptr, nullptr));
  platform::PlatformEvent event;
  event.timestamp_ns = SDL_GetTicksNS();
  event.window_id = SDL_GetWindowID(window);
  event.payload = motion;
  g_platform_event_observer.Notify(event);
}

}  // namespace

bool PumpEvents() {
  ApplyShowWindowRequest();
  MaybeRequestFullscreenReadiness();
  MaybeQueueInputReadinessSequence();
  if (g_text_input_owner != nullptr && !g_text_input_owner->Pump()) {
    std::fprintf(stderr, "  [input] SDL text-input state update failed\n");
  }
  if (g_pointer_capture_owner != nullptr &&
      !g_pointer_capture_owner->Pump(g_text_input_owner != nullptr &&
                                     g_text_input_owner->active())) {
    std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
  }
  NotifyPointerRecenter();
  platform::PlatformEvent pending_motion{};
  bool has_pending_motion = false;

  auto flush_motion = [&]() {
    if (has_pending_motion) {
      g_platform_event_observer.Notify(pending_motion);
      has_pending_motion = false;
      pending_motion = {};
    }
  };

  SDL_Event event;
  // Pump + PeepEvents drains without SDL_WaitEventTimeoutNS. Unthrottled
  // ticks only ingest OS events every 4ms so the leader does not contend
  // with the render thread on wl_display thousands of times per second.
  constexpr uint64_t kUnthrottledPumpIntervalNs = 4000000ULL;
  static uint64_t last_os_pump_ns = 0;
  const uint64_t now_ns = SDL_GetTicksNS();
  if (!UnthrottledPresentationRequested() || last_os_pump_ns == 0 ||
      now_ns - last_os_pump_ns >= kUnthrottledPumpIntervalNs) {
    SDL_PumpEvents();
    last_os_pump_ns = now_ns;
  }
  while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FIRST,
                        SDL_EVENT_LAST) > 0) {
    if (event.type != SDL_EVENT_MOUSE_MOTION) {
      flush_motion();
    }
    if (SdlEventTraceEnabled()) {
      std::fprintf(stderr, "  [window] SDL event type=%u\n", event.type);
    }
    SDL_Window* event_window = SDL_GetWindowFromEvent(&event);
    SDL_Window* game_window = GameSdlWindow();
    // Some desktops deliver keys with no window ID.
    const bool for_game = game_window != nullptr &&
                          (event_window == game_window || event_window == nullptr);
    const bool close_request = event.type == SDL_EVENT_QUIT ||
                               event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    // Nightcap's own quit, such as a test launch's automatic exit, is never
    // ignored: only RequestQuit sets the flag before its event arrives.
    if (close_request && !g_state.quit_requested &&
        ShouldIgnoreCloseRequest()) {
      continue;
    }
    if (event.type == SDL_EVENT_QUIT) {
      g_state.quit_requested = true;
      // The client may exit the process without the host shutting down.
      (void)PersistWindowState();
    }
    if (for_game && event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
      if (g_text_input_owner != nullptr) {
        g_text_input_owner->OnFocusLost();
      }
      if (g_pointer_capture_owner != nullptr &&
          !g_pointer_capture_owner->OnFocusLost()) {
        std::fprintf(stderr,
                     "  [input] failed to release pointer after focus loss\n");
      }
    }
    if (for_game && event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
      if (g_text_input_owner != nullptr) {
        g_text_input_owner->OnFocusGained();
      }
      if (g_pointer_capture_owner != nullptr &&
          !g_pointer_capture_owner->OnFocusGained(
              g_text_input_owner != nullptr && g_text_input_owner->active())) {
        std::fprintf(stderr,
                     "  [input] failed to restore pointer after focus gain\n");
      }
    }

    const bool geometry_changed = event.type == SDL_EVENT_WINDOW_MOVED ||
                                  event.type == SDL_EVENT_WINDOW_RESIZED ||
                                  event.type == SDL_EVENT_WINDOW_MAXIMIZED ||
                                  event.type == SDL_EVENT_WINDOW_RESTORED;
    const bool fullscreen_changed =
        event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
        event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN;
    if (for_game && (geometry_changed || fullscreen_changed)) {
      CaptureWindowState();
      if (fullscreen_changed) {
        g_state.persisted_window.fullscreen =
            event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
        std::fprintf(stderr,
                     "  [fullscreen] SDL transition committed state=%s\n",
                     event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN
                         ? "fullscreen"
                         : "windowed");
      }
      MarkWindowStateDirty(fullscreen_changed);
    }
    if (for_game &&
        (event.type == SDL_EVENT_WINDOW_RESIZED ||
         event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
         event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED ||
         fullscreen_changed) &&
        g_text_input_owner != nullptr &&
        !g_text_input_owner->OnViewportChanged()) {
      std::fprintf(stderr,
                   "  [input] SDL text-input area reapply failed after "
                   "resize\n");
    }

    const bool fullscreen_shortcut =
        for_game && HandleFullscreenShortcut(event);
    platform::PlatformEvent platform_event;
    const bool converted = platform::ConvertSdlEvent(
        event_window != nullptr ? event_window : game_window, event,
        &platform_event);
    if (converted && !fullscreen_shortcut) {
      if (event.type == SDL_EVENT_MOUSE_MOTION) {
        // Before coalescing, so each SDL event is traced as it arrived, and
        // before the release delta is dropped, so the trace shows it.
        static RightDragMotionTrace drag_trace;
        if (auto* motion = std::get_if<platform::MouseMotionEvent>(
                &platform_event.payload)) {
          for (const std::string& line : drag_trace.Observe(*motion)) {
            std::fputs(line.c_str(), stderr);
          }
          if (for_game && !motion->relative &&
              g_pointer_capture_owner != nullptr &&
              g_pointer_capture_owner->TakeCaptureReleaseMotion(
                  platform_event.timestamp_ns / 1000000ULL,
                  motion->delta_x != 0.0f || motion->delta_y != 0.0f)) {
            motion->delta_x = 0.0f;
            motion->delta_y = 0.0f;
          }
        }
        if (!has_pending_motion) {
          pending_motion = platform_event;
          has_pending_motion = true;
        } else {
          auto* cur =
              std::get_if<platform::MouseMotionEvent>(&pending_motion.payload);
          const auto* nxt =
              std::get_if<platform::MouseMotionEvent>(&platform_event.payload);
          if (cur != nullptr && nxt != nullptr &&
              cur->relative == nxt->relative &&
              pending_motion.window_id == platform_event.window_id) {
            cur->delta_x += nxt->delta_x;
            cur->delta_y += nxt->delta_y;
            cur->x = nxt->x;
            cur->y = nxt->y;
            cur->buttons = nxt->buttons;
            pending_motion.timestamp_ns = platform_event.timestamp_ns;
          } else {
            flush_motion();
            pending_motion = platform_event;
            has_pending_motion = true;
          }
        }
      } else {
        g_platform_event_observer.Notify(platform_event);
      }
    }
    if (for_game && converted && !fullscreen_shortcut &&
        event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
        (event.key.scancode == SDL_SCANCODE_LSHIFT ||
         event.key.scancode == SDL_SCANCODE_RSHIFT) &&
        g_pointer_capture_owner != nullptr &&
        !g_pointer_capture_owner->OnShiftKeyPressed(
            g_text_input_owner != nullptr && g_text_input_owner->active())) {
      std::fprintf(stderr,
                   "  [input] SDL shift-lock pointer capture update failed\n");
    }
    if (for_game &&
        (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
         event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
        event.button.button == SDL_BUTTON_RIGHT &&
        g_pointer_capture_owner != nullptr &&
        !g_pointer_capture_owner->OnRightButton(
            event.button.down,
            g_text_input_owner != nullptr && g_text_input_owner->active(),
            window::PointerPosition{event.button.x, event.button.y})) {
      std::fprintf(stderr,
                   "  [input] SDL right-button pointer capture update failed\n");
    }
  }
  flush_motion();
  NotifyPointerRecenter();
  MaybePersistWindowState();
  static const char* auto_exit_value =
      GetEnvNonEmpty("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS");
  if (!g_state.quit_requested && auto_exit_value != nullptr) {
    char* end = nullptr;
    const long delay_ms = std::strtol(auto_exit_value, &end, 10);
    const uint64_t first_present_ns =
        g_first_present_ticks_ns.load(std::memory_order_acquire);
    if (end != auto_exit_value && delay_ms > 0 && first_present_ns != 0) {
      const uint64_t elapsed_ns = SDL_GetTicksNS() - first_present_ns;
      if (elapsed_ns >= static_cast<uint64_t>(delay_ms) * 1000000ULL) {
        std::fprintf(stderr,
                     "  [window] automatic exit requested %ld ms after first "
                     "present\n",
                     delay_ms);
        RequestQuit();
      }
    }
  }
  return !g_state.quit_requested;
}

void WaitEvents(int timeout_ms) {
  if (g_state.initialised && timeout_ms > 0) {
    (void)SDL_WaitEventTimeout(nullptr, timeout_ms);
  }
}

void Wake() {
  SDL_Event event{};
  event.type = SDL_EVENT_USER;
  SDL_PushEvent(&event);
}

bool UnthrottledPresentationRequested() {
  const auto policy = graphics::CachedPresentModePolicy();
  return policy == graphics::PresentModePolicy::kUnthrottled ||
         policy == graphics::PresentModePolicy::kImmediate;
}

void Shutdown() {
  g_platform_event_observer.Deactivate();
  g_present_lifecycle.Deactivate();
  if (!g_state.initialised) {
    ResetPointerCaptureOwner();
    g_pointer_capture_backend.reset();
    g_text_input_owner.reset();
    g_text_input_backend.reset();
    return;
  }
  if (WindowTraceEnabled()) {
    std::fprintf(stderr, "  [window] Shutdown window=%p\n",
                 static_cast<void*>(GameSdlWindow()));
  }
  (void)PersistWindowState();
  ReleaseGameWindowOwners();
  // PresentLifecycleGate has drained every swap.
  g_state.sdl_window.store(nullptr, std::memory_order_release);
  for (const std::uint32_t window : g_windows) {
    if (SDL_Window* sdl_window = SDL_GetWindowFromID(window)) {
      SDL_DestroyWindow(sdl_window);
    }
  }
  g_windows.clear();
  SDL_Quit();
  g_state.initialised = false;
  g_state.quit_requested = false;
  g_state.visible = false;
  g_state.show_requested = false;
  g_state.input_test_sequence_queued = false;
  g_state.fullscreen_readiness_requested = false;
  g_state.fullscreen_readiness_return_requested = false;
  g_state.fullscreen_readiness_present_baseline = 0;
  g_state.state_persistence_active = false;
  g_state.state_persistence_dirty = false;
  g_state.state_persistence_change_ticks_ns = 0;
  g_state.persisted_window = {};
  g_show_window_requested.store(false, std::memory_order_relaxed);
  g_real_swap_count.store(0, std::memory_order_relaxed);
  g_first_present_ticks_ns.store(0, std::memory_order_relaxed);
}

}  // namespace nightcap::window
