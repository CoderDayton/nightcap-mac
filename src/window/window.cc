// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/window.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <variant>

#include "nightcap/graphics/present_mode_policy.h"
#include "nightcap/platform/application.h"
#include "nightcap/platform/display_refresh.h"
#include "nightcap/runtime/memory_limit.h"
#include "window/creation_policy.h"
#include "window/host_surface_commit_gate.h"
#include "window/present_gate.h"
#include "window/right_drag_motion_trace.h"
#include "window/state_store.h"

namespace nightcap::window {
namespace {

constexpr std::uint64_t kQuietSaveNs = 250'000'000;
constexpr std::uint64_t kRetrySaveNs = 1'000'000'000;
constexpr std::uint64_t kFullscreenSettleNs = 2'000'000'000;
constexpr std::uint64_t kUnthrottledPumpNs = 4'000'000;
constexpr std::uint64_t kPerfIntervalNs = 60'000'000'000;
constexpr int kMinOverlapPx = 64;

bool Enabled(const char* name) {
  const char* value = std::getenv(name);
  return value != nullptr && value[0] != '\0' && std::string_view(value) != "0";
}

long ParsePositive(const char* name) {
  const char* value = std::getenv(name);
  if (value == nullptr || value[0] == '\0') return 0;
  char* end = nullptr;
  const long parsed = std::strtol(value, &end, 10);
  return *end == '\0' && parsed > 0 ? parsed : 0;
}

class ObserverGate {
 public:
  bool Activate() {
    const std::lock_guard lock(mutex_);
    if (active_) return false;
    active_ = true;
    return true;
  }

  void Deactivate() {
    std::unique_lock lock(mutex_);
    active_ = false;
    DropLocked(lock);
  }

  bool Set(PlatformEventObserver observer, void* context) {
    if (observer == nullptr || context == nullptr) return false;
    const std::lock_guard lock(mutex_);
    if (!active_ || observer_ != nullptr) return false;
    observer_ = observer;
    context_ = context;
    return true;
  }

  void Clear() {
    std::unique_lock lock(mutex_);
    DropLocked(lock);
  }

  void Notify(const platform::PlatformEvent& event) {
    std::unique_lock lock(mutex_);
    const PlatformEventObserver observer = observer_;
    void* const context = context_;
    if (observer == nullptr) return;
    ++in_flight_;
    notifier_ = std::this_thread::get_id();
    lock.unlock();
    observer(context, event);
    lock.lock();
    --in_flight_;
    notifier_ = std::thread::id();
    condition_.notify_all();
  }

 private:
  void DropLocked(std::unique_lock<std::mutex>& lock) {
    observer_ = nullptr;
    context_ = nullptr;
    if (notifier_ == std::this_thread::get_id()) return;
    condition_.wait(lock, [this] { return in_flight_ == 0; });
  }

  std::mutex mutex_;
  std::condition_variable condition_;
  bool active_ = false;
  PlatformEventObserver observer_ = nullptr;
  void* context_ = nullptr;
  std::size_t in_flight_ = 0;
  std::thread::id notifier_;
};

struct TableEntry {
  SDL_Window* window = nullptr;
  bool game = false;
};

std::uint64_t PresentedFrames();
std::uint64_t NowMs();

struct PointerState {
  PointerState(SDL_Window* window)
      : backend(window), owner(&backend, &PresentedFrames, &NowMs) {}
  SdlPointerCaptureBackend backend;
  WindowPointerCaptureOwner owner;
};

struct Host {
  bool high_dpi = false;
  bool ignore_close = false;
  long auto_exit_ms = 0;
  bool wayland = false;
  std::thread::id main_thread = std::this_thread::get_id();
  std::string title;

  bool persistence_active = false;
  std::filesystem::path state_path;
  PersistedWindowState state;
  std::optional<bool> wanted_fullscreen;
  std::uint64_t wanted_since_ns = 0;
  bool dirty = false;
  std::uint64_t dirty_since_ns = 0;
  bool failed = false;
  std::uint64_t failed_at_ns = 0;

  SDL_Window* game_window = nullptr;
  std::uint32_t game_id = 0;
  bool show_wanted = false;
  bool shown = false;
  std::unique_ptr<SdlTextInputBackend> text_backend;
  std::shared_ptr<WindowTextInputOwner> text_owner;

  bool quit_requested = false;
  bool own_quit_pending = false;
  bool auto_exit_sent = false;
  bool has_os_pumped = false;
  std::uint64_t last_os_pump_ns = 0;
  RightDragMotionTrace drag_trace;
  std::optional<platform::PlatformEvent> pending_motion;
  std::uint64_t perf_last_ns = 0;
  std::uint64_t perf_last_presents = 0;
};

std::filesystem::path g_state_path;
PresentGate g_present_gate;
ObserverGate g_observer;
std::mutex g_table_mutex;
std::unordered_map<std::uint32_t, TableEntry> g_table;
std::mutex g_pointer_mutex;
std::shared_ptr<PointerState> g_pointer;
std::shared_ptr<WindowTextInputOwner> g_text_owner;
std::unique_ptr<Host> g_host;
std::atomic<bool> g_initialised{false};
std::atomic<std::uint32_t> g_game_id{0};
std::atomic<std::uint64_t> g_presents{0};
std::atomic<std::uint64_t> g_first_present_ns{0};
std::atomic<bool> g_show_request{false};
std::atomic<std::uint32_t> g_wake_type{0};
std::atomic<bool> g_trace{false};
std::atomic<bool> g_swap_logged{false};

std::uint64_t PresentedFrames() { return g_presents.load(std::memory_order_relaxed); }
std::uint64_t NowMs() { return SDL_GetTicks(); }

std::shared_ptr<PointerState> Pointer() {
  const std::lock_guard lock(g_pointer_mutex);
  return g_pointer;
}

std::shared_ptr<WindowTextInputOwner> TextOwner() {
  const std::lock_guard lock(g_pointer_mutex);
  return g_text_owner;
}

std::optional<TableEntry> Lookup(std::uint32_t id) {
  const std::lock_guard lock(g_table_mutex);
  const auto found = g_table.find(id);
  if (found == g_table.end()) return std::nullopt;
  return found->second;
}

Host* MainHost() {
  Host* host = g_host.get();
  if (host == nullptr) return nullptr;
  assert(host->main_thread == std::this_thread::get_id());
  return host;
}

bool TextActive(const Host& host) { return host.text_owner != nullptr && host.text_owner->active(); }

void CaptureGeometry(Host& host) {
  if (host.game_window == nullptr) return;
  const SDL_WindowFlags flags = SDL_GetWindowFlags(host.game_window);
  host.state.fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
  host.state.maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
  if (!host.state.fullscreen && !host.state.maximized) {
    int width = 0, height = 0;
    if (SDL_GetWindowSize(host.game_window, &width, &height) && width >= kMinimumWindowWidth &&
        height >= kMinimumWindowHeight) {
      host.state.width = width;
      host.state.height = height;
    }
    int x = 0, y = 0;
    if (!host.wayland && SDL_GetWindowPosition(host.game_window, &x, &y)) {
      host.state.x = x;
      host.state.y = y;
      host.state.has_position = true;
    }
  }
  if (host.wanted_fullscreen) host.state.fullscreen = *host.wanted_fullscreen;
}

bool WriteState(Host& host) {
  if (!host.persistence_active || host.game_window == nullptr) {
    host.dirty = false;
    return true;
  }
  CaptureGeometry(host);
  const Status stored = StoreWindowState(host.state_path, host.state);
  if (!stored.ok()) {
    std::fprintf(stderr, "  [window-state] save failed: %s\n", stored.message().c_str());
    host.failed = true;
    host.failed_at_ns = SDL_GetTicksNS();
    return false;
  }
  host.dirty = false;
  host.failed = false;
  return true;
}

void SaveNow(Host& host) {
  if (!host.persistence_active) return;
  if (!WriteState(host)) host.dirty = true;
}

void SaveSoon(Host& host) {
  if (!host.persistence_active) return;
  host.dirty = true;
  host.dirty_since_ns = SDL_GetTicksNS();
}

void SaveWhenQuiet(Host& host) {
  if (!host.dirty) return;
  const std::uint64_t now = SDL_GetTicksNS();
  if (now - host.dirty_since_ns < kQuietSaveNs) return;
  if (host.failed && now - host.failed_at_ns < kRetrySaveNs) return;
  if (!WriteState(host)) host.dirty = true;
}

void ShowGame(Host& host, const char* why) {
  if (host.game_window == nullptr || host.shown) return;
  {
    HostSurfaceCommitGate::MainThreadScope scope(ProcessHostSurfaceCommitGate());
    SDL_ShowWindow(host.game_window);
    SDL_RaiseWindow(host.game_window);
  }
  host.shown = true;
  std::fprintf(stderr, "  [window] shown %s\n", why);
}

bool GameIsFullscreen(const Host& host) {
  if (host.wanted_fullscreen) return *host.wanted_fullscreen;
  return host.game_window != nullptr && (SDL_GetWindowFlags(host.game_window) & SDL_WINDOW_FULLSCREEN) != 0;
}

bool ChangeFullscreen(Host& host, bool fullscreen, const char* reason) {
  if (host.game_window == nullptr) return false;
  const bool current = (SDL_GetWindowFlags(host.game_window) & SDL_WINDOW_FULLSCREEN) != 0;
  if (current == fullscreen && !host.wanted_fullscreen) {
    host.state.fullscreen = fullscreen;
    return true;
  }
  CaptureGeometry(host);
  bool ok = false;
  {
    HostSurfaceCommitGate::MainThreadScope scope(ProcessHostSurfaceCommitGate());
    ok = SDL_SetWindowFullscreen(host.game_window, fullscreen);
  }
  if (!ok) {
    std::fprintf(stderr, "  [fullscreen] SDL request failed: %s\n", SDL_GetError());
    return false;
  }
  std::fprintf(stderr, "  [fullscreen] %s requested state=%s\n", reason, fullscreen ? "fullscreen" : "windowed");
  host.wanted_fullscreen = fullscreen;
  host.wanted_since_ns = SDL_GetTicksNS();
  host.state.fullscreen = fullscreen;
  SaveSoon(host);
  return true;
}

bool OverlapsADisplay(const PersistedWindowState& state) {
  int count = 0;
  SDL_DisplayID* displays = SDL_GetDisplays(&count);
  if (displays == nullptr) return false;
  const SDL_Rect window{state.x, state.y, state.width, state.height};
  bool overlaps = false;
  for (int i = 0; i < count && !overlaps; ++i) {
    SDL_Rect bounds{};
    SDL_Rect common{};
    if (SDL_GetDisplayBounds(displays[i], &bounds) && SDL_GetRectIntersection(&window, &bounds, &common)) {
      overlaps = common.w >= kMinOverlapPx && common.h >= kMinOverlapPx;
    }
  }
  SDL_free(displays);
  return overlaps;
}

void NotifyFlush(Host& host) {
  if (!host.pending_motion) return;
  const platform::PlatformEvent event = std::move(*host.pending_motion);
  host.pending_motion.reset();
  g_observer.Notify(event);
}

void SendRecenter(Host& host, PointerState& pointer) {
  if (host.game_window == nullptr || !pointer.owner.TakePointerRecenter()) return;
  int width = 0, height = 0;
  SDL_GetWindowSize(host.game_window, &width, &height);
  platform::MouseMotionEvent motion;
  motion.x = static_cast<float>(width) / 2.0F;
  motion.y = static_cast<float>(height) / 2.0F;
  motion.buttons = SDL_GetMouseState(nullptr, nullptr);
  platform::PlatformEvent event;
  event.timestamp_ns = SDL_GetTicksNS();
  event.window_id = host.game_id;
  event.payload = motion;
  g_observer.Notify(event);
}

bool IsGeometryEvent(std::uint32_t type) {
  return type == SDL_EVENT_WINDOW_MOVED || type == SDL_EVENT_WINDOW_RESIZED ||
         type == SDL_EVENT_WINDOW_MAXIMIZED || type == SDL_EVENT_WINDOW_RESTORED;
}

bool IsViewportEvent(std::uint32_t type) {
  return type == SDL_EVENT_WINDOW_RESIZED || type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
         type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED || type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
         type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN;
}

void HandleEvent(Host& host, const SDL_Event& event, PointerState* pointer) {
  SDL_Window* event_window = SDL_GetWindowFromEvent(&event);
  const bool for_game = host.game_window != nullptr && (event_window == host.game_window || event_window == nullptr);
  const std::uint32_t type = event.type;

  if (type == SDL_EVENT_QUIT || type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
    const bool own = type == SDL_EVENT_QUIT && host.own_quit_pending;
    if (own) host.own_quit_pending = false;
    if (host.ignore_close && !own && (type == SDL_EVENT_QUIT || for_game)) return;
    if (type == SDL_EVENT_QUIT) {
      host.quit_requested = true;
      SaveNow(host);
    }
  }

  if (for_game && event_window != nullptr) {
    if (type == SDL_EVENT_WINDOW_FOCUS_LOST && pointer != nullptr && !pointer->owner.OnFocusLost()) {
      std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
    }
    if (type == SDL_EVENT_WINDOW_FOCUS_GAINED && pointer != nullptr &&
        !pointer->owner.OnFocusGained(TextActive(host))) {
      std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
    }
    if (IsGeometryEvent(type)) {
      CaptureGeometry(host);
      SaveSoon(host);
    }
    if (type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
      const bool entered = type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
      if (host.wanted_fullscreen == entered) host.wanted_fullscreen.reset();
      host.state.fullscreen = entered;
      std::fprintf(stderr, "  [fullscreen] SDL transition committed state=%s\n", entered ? "fullscreen" : "windowed");
      SaveNow(host);
    }
    if (IsViewportEvent(type) && host.text_owner != nullptr && !host.text_owner->OnViewportChanged()) {
      std::fprintf(stderr, "  [input] SDL text-input state update failed\n");
    }
  }

  const bool key_event = type == SDL_EVENT_KEY_DOWN || type == SDL_EVENT_KEY_UP;
  if (for_game && key_event && event.key.scancode == SDL_SCANCODE_F11) {
    if (type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
      ChangeFullscreen(host, !GameIsFullscreen(host), "F11");
    }
    return;
  }

  platform::PlatformEvent out;
  if (!platform::ConvertSdlEvent(event_window != nullptr ? event_window : host.game_window, event, &out)) return;

  if (auto* motion = std::get_if<platform::MouseMotionEvent>(&out.payload)) {
    for (const std::string& line : host.drag_trace.Observe(*motion)) std::fputs(line.c_str(), stderr);
    if (for_game && !motion->relative && pointer != nullptr) {
      const bool has_delta = motion->delta_x != 0.0F || motion->delta_y != 0.0F;
      if (pointer->owner.TakeCaptureReleaseMotion(out.timestamp_ns / 1'000'000, has_delta)) {
        motion->delta_x = 0.0F;
        motion->delta_y = 0.0F;
      }
    }
    if (host.pending_motion && host.pending_motion->window_id == out.window_id) {
      auto* pending = std::get_if<platform::MouseMotionEvent>(&host.pending_motion->payload);
      if (pending != nullptr && pending->relative == motion->relative) {
        pending->delta_x += motion->delta_x;
        pending->delta_y += motion->delta_y;
        pending->x = motion->x;
        pending->y = motion->y;
        pending->buttons = motion->buttons;
        host.pending_motion->timestamp_ns = out.timestamp_ns;
        return;
      }
    }
    NotifyFlush(host);
    host.pending_motion = std::move(out);
    return;
  }

  NotifyFlush(host);
  g_observer.Notify(out);

  if (!for_game || pointer == nullptr) return;
  if (type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
      (event.key.scancode == SDL_SCANCODE_LSHIFT || event.key.scancode == SDL_SCANCODE_RSHIFT)) {
    if (!pointer->owner.OnShiftKeyPressed(TextActive(host))) {
      std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
    }
  }
  if (const auto* button = std::get_if<platform::MouseButtonEvent>(&out.payload);
      button != nullptr && button->button == SDL_BUTTON_RIGHT) {
    if (!pointer->owner.OnRightButton(button->pressed, TextActive(host), PointerPosition{button->x, button->y})) {
      std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
    }
  }
}

void LogPerf(Host& host) {
  const std::uint64_t now = SDL_GetTicksNS();
  if (host.perf_last_ns == 0) {
    host.perf_last_ns = now;
    host.perf_last_presents = PresentedFrames();
    return;
  }
  if (now - host.perf_last_ns < kPerfIntervalNs) return;
  const runtime::ProcessMemoryUsage memory = runtime::ReadCurrentProcessMemory();
  const std::uint64_t presents = PresentedFrames();
  const double seconds = static_cast<double>(now - host.perf_last_ns) / 1e9;
  const double fps = static_cast<double>(presents - host.perf_last_presents) / seconds;
  host.perf_last_ns = now;
  host.perf_last_presents = presents;
  if (!memory.valid) return;
  std::fprintf(stderr, "  [perf] process rss_mib=%llu swap_mib=%llu threads=%llu fds=%d presents=%llu fps=%.1f\n",
               static_cast<unsigned long long>(memory.resident_bytes >> 20),
               static_cast<unsigned long long>(memory.swap_bytes >> 20),
               static_cast<unsigned long long>(memory.threads), runtime::CountOpenFileDescriptors(),
               static_cast<unsigned long long>(presents), fps);
}

bool NoteFramePresented(bool game) {
  if (!game) return true;
  const std::uint64_t count = g_presents.fetch_add(1, std::memory_order_relaxed) + 1;
  if (count == 1) {
    g_first_present_ns.store(std::max<std::uint64_t>(SDL_GetTicksNS(), 1), std::memory_order_relaxed);
    g_show_request.store(true, std::memory_order_release);
    std::fprintf(stderr, "  [window] first Roblox frame presented\n");
  }
  if (g_trace.load(std::memory_order_relaxed) && (count <= 20 || count % 60 == 0)) {
    std::fprintf(stderr, "  [window] SwapBuffers #%llu\n", static_cast<unsigned long long>(count));
  }
  return true;
}

void ReleaseGameOwners(Host& host) {
  std::shared_ptr<PointerState> pointer;
  {
    const std::lock_guard lock(g_pointer_mutex);
    pointer = std::move(g_pointer);
    g_text_owner.reset();
  }
  if (host.text_owner != nullptr) host.text_owner->Shutdown();
  host.text_owner.reset();
  host.text_backend.reset();
  if (pointer != nullptr && !pointer->owner.Shutdown()) {
    std::fprintf(stderr, "  [input] SDL pointer capture shutdown failed\n");
  }
}

}

Result<void> ConfigureWindowStatePersistence(const std::filesystem::path& path) {
  if (g_initialised.load()) return fail("window state persistence must be configured before Init");
  if (!path.is_absolute()) return fail("window state path must be absolute: " + path.string());
  g_state_path = path.lexically_normal();
  return {};
}

bool Init(int width, int height, const char* title) {
  if (g_initialised.load()) return true;
  if (const Status metadata = platform::ConfigureSdlApplicationMetadata(); !metadata) {
    std::fprintf(stderr, "  [window] SDL application metadata failed: %s\n", metadata.message().c_str());
    return false;
  }

  auto host = std::make_unique<Host>();
  host->high_dpi = Enabled("NIGHTCAP_WIN_HIGH_DPI");
  host->ignore_close = Enabled("NIGHTCAP_IGNORE_WINDOW_CLOSE");
  host->auto_exit_ms = ParsePositive("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS");
  const bool trace =
      Enabled("NIGHTCAP_WINDOW_TRACE") || Enabled("NIGHTCAP_TRACE_ALL") || Enabled("NIGHTCAP_FULL_TRACE");

  host->state.width = width;
  host->state.height = height;
  host->state.configured_width = width;
  host->state.configured_height = height;
  host->state.has_configured_size = true;
  host->persistence_active = !g_state_path.empty() && host->auto_exit_ms == 0;
  if (host->persistence_active) {
    host->state_path = g_state_path;
    const WindowStateLoadResult loaded = LoadWindowState(host->state_path);
    if (!loaded) {
      std::fprintf(stderr, "  [window-state] restore ignored: %s\n", loaded.status.message().c_str());
    } else if (loaded.found) {
      const PersistedWindowState& saved = loaded.state;
      host->state = saved;
      host->state.configured_width = width;
      host->state.configured_height = height;
      host->state.has_configured_size = true;
      if (RestoredSizeApplies(saved, width, height)) {
        std::fprintf(stderr, "  [window-state] restored logical=%dx%d fullscreen=%d maximized=%d position=%s\n",
                     saved.width, saved.height, saved.fullscreen ? 1 : 0, saved.maximized ? 1 : 0,
                     saved.has_position ? "saved" : "compositor");
      } else {
        host->state.width = width;
        host->state.height = height;
        std::fprintf(stderr,
                     "  [window-state] configured logical=%dx%d replaces saved=%dx%d fullscreen=%d maximized=%d "
                     "position=%s\n",
                     width, height, saved.width, saved.height, saved.fullscreen ? 1 : 0, saved.maximized ? 1 : 0,
                     saved.has_position ? "saved" : "compositor");
      }
    }
  }
  host->title = title != nullptr && title[0] != '\0' ? title : "Roblox";

  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
    std::fprintf(stderr, "  [window] SDL_Init failed: %s\n", SDL_GetError());
    return false;
  }
  SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  if (!SDL_GL_LoadLibrary(nullptr)) {
    std::fprintf(stderr, "  [window] SDL_GL_LoadLibrary failed: %s\n", SDL_GetError());
  }
  const char* driver = SDL_GetCurrentVideoDriver();
  host->wayland = driver != nullptr && std::string_view(driver) == "wayland";

  g_wake_type.store(SDL_RegisterEvents(1));
  g_game_id.store(0);
  g_presents.store(0);
  g_first_present_ns.store(0);
  g_show_request.store(false);
  g_swap_logged.store(false);
  g_trace.store(trace);
  g_host = std::move(host);
  g_initialised.store(true);

  const bool present_ok = g_present_gate.Activate();
  const bool observer_ok = g_observer.Activate();
  if (!present_ok || !observer_ok) {
    std::fprintf(stderr, "  [window] host gates already active\n");
    Shutdown();
    return false;
  }
  std::fprintf(stderr, "  [window] SDL video driver=%s\n", driver != nullptr ? driver : "unknown");
  return true;
}

std::uint32_t CreateWindow(const WindowOptions& options) {
  if (!g_initialised.load()) return 0;
  Host& host = *MainHost();
  const bool game = !options.scratch && host.game_id == 0;

  SDL_WindowFlags flags = SDL_WINDOW_HIDDEN;
  flags = ApplyHighPixelDensityWindowFlag(flags, host.high_dpi);
  if (options.surface == Surface::kOpenGl) flags |= SDL_WINDOW_OPENGL;
  if (options.surface == Surface::kVulkan) flags |= SDL_WINDOW_VULKAN;
  if (options.resizable || game) flags |= SDL_WINDOW_RESIZABLE;
  if (!game && options.borderless) flags |= SDL_WINDOW_BORDERLESS;
  WindowStartupPresentationPlan plan;
  if (game && host.persistence_active) plan = PlanWindowStartupPresentation(host.state);
  if (plan.fullscreen_at_creation) flags |= SDL_WINDOW_FULLSCREEN;

  const int width = game ? host.state.width : options.width;
  const int height = game ? host.state.height : options.height;
  const std::string& title = game ? host.title : options.title;
  SDL_Window* window = SDL_CreateWindow(title.c_str(), width, height, flags);
  if (window == nullptr && (flags & SDL_WINDOW_OPENGL) != 0) {
    std::fprintf(stderr, "  [window] OpenGL window creation failed (%s); retrying without OpenGL\n", SDL_GetError());
    flags &= ~static_cast<SDL_WindowFlags>(SDL_WINDOW_OPENGL);
    window = SDL_CreateWindow(title.c_str(), width, height, flags);
  }
  if (window == nullptr) {
    std::fprintf(stderr, "  [window] SDL_CreateWindow failed: %s\n", SDL_GetError());
    return 0;
  }
  if (const Status icon = platform::ApplySdlWindowIcon(window); !icon) {
    std::fprintf(stderr, "  [window] window icon failed: %s\n", icon.message().c_str());
  }
  const std::uint32_t id = SDL_GetWindowID(window);

  if (!game) {
    if (!options.scratch) SDL_SetWindowPosition(window, options.x, options.y);
    const std::lock_guard lock(g_table_mutex);
    g_table[id] = TableEntry{window, false};
    return id;
  }

  SDL_SetWindowMinimumSize(window, kMinimumWindowWidth, kMinimumWindowHeight);
  if (!host.state.has_position) {
    SDL_SetWindowPosition(window, options.x, options.y);
  } else if (!host.wayland) {
    if (OverlapsADisplay(host.state)) {
      SDL_SetWindowPosition(window, host.state.x, host.state.y);
    } else {
      std::fprintf(stderr, "  [window-state] saved position is outside active displays; using compositor placement\n");
    }
  }
  if (plan.maximize_after_constraints) SDL_MaximizeWindow(window);

  int actual_width = 0, actual_height = 0;
  SDL_GetWindowSize(window, &actual_width, &actual_height);
  std::fprintf(stderr, "  [window] SDL3 window created (%dx%d)\n", actual_width, actual_height);
  const platform::DisplayRefreshCapabilities refresh = platform::QuerySdlDisplayRefreshCapabilities(window);
  if (refresh.valid()) {
    std::fprintf(stderr, "  [window] display refresh current=%.3f Hz modes=%zu\n", static_cast<double>(refresh.current_hz),
                 refresh.supported_hz.size());
  } else {
    std::fprintf(stderr, "  [window] display refresh unavailable\n");
  }

  host.text_backend = std::make_unique<SdlTextInputBackend>(window);
  host.text_owner = std::make_shared<WindowTextInputOwner>(host.text_backend.get());
  host.text_owner->SetEnabled(true);
  {
    auto pointer = std::make_shared<PointerState>(window);
    const std::lock_guard lock(g_pointer_mutex);
    g_pointer = std::move(pointer);
    g_text_owner = host.text_owner;
  }
  host.game_window = window;
  host.game_id = id;
  host.shown = false;
  {
    const std::lock_guard lock(g_table_mutex);
    g_table[id] = TableEntry{window, true};
  }
  g_game_id.store(id);
  std::fprintf(stderr, "  [window] hidden until first Roblox frame\n");
  return id;
}

void DestroyWindow(std::uint32_t id) {
  const std::optional<TableEntry> entry = Lookup(id);
  if (!entry) return;
  Host* host = MainHost();
  if (entry->game && host != nullptr) {
    SaveNow(*host);
    ReleaseGameOwners(*host);
  }
  {
    const PresentGate::Scope scope = g_present_gate.Enter();
    if (entry->game) {
      g_game_id.store(0);
      if (host != nullptr) {
        host->game_window = nullptr;
        host->game_id = 0;
        host->shown = false;
        host->pending_motion.reset();
        host->wanted_fullscreen.reset();
        host->perf_last_presents = 0;
      }
      g_presents.store(0);
      g_first_present_ns.store(0);
      g_show_request.store(false);
    }
    const std::lock_guard lock(g_table_mutex);
    g_table.erase(id);
  }
  SDL_DestroyWindow(entry->window);
}

SDL_Window* FindWindow(std::uint32_t window) {
  const std::optional<TableEntry> entry = Lookup(window);
  return entry ? entry->window : nullptr;
}

std::uint32_t GameWindow() { return g_game_id.load(); }

void ShowWindow(std::uint32_t id, bool visible) {
  const std::optional<TableEntry> entry = Lookup(id);
  if (!entry) return;
  if (!entry->game) {
    if (visible) {
      SDL_ShowWindow(entry->window);
    } else {
      SDL_HideWindow(entry->window);
    }
    return;
  }
  Host* host = MainHost();
  if (host == nullptr) return;
  host->show_wanted = visible;
  if (!visible) {
    if (host->shown) {
      SaveNow(*host);
      SDL_HideWindow(host->game_window);
      host->shown = false;
    }
    return;
  }
  if (HasPresentedFrame()) ShowGame(*host, "on request");
}

bool SetFullscreen(std::uint32_t id, bool fullscreen) {
  const std::optional<TableEntry> entry = Lookup(id);
  if (!entry) return false;
  if (!entry->game) return SDL_SetWindowFullscreen(entry->window, fullscreen);
  Host* host = MainHost();
  return host != nullptr && ChangeFullscreen(*host, fullscreen, "client request");
}

bool PumpEvents() {
  if (!g_initialised.load()) return false;
  Host& host = *MainHost();
  const std::shared_ptr<PointerState> pointer = Pointer();

  if (g_show_request.exchange(false, std::memory_order_acq_rel)) {
    if (host.game_window == nullptr) {
      g_show_request.store(true, std::memory_order_release);
    } else if (host.show_wanted) {
      ShowGame(host, "on first frame");
    }
  }

  if (host.text_owner != nullptr && !host.text_owner->Pump()) {
    std::fprintf(stderr, "  [input] SDL text-input state update failed\n");
  }
  if (pointer != nullptr && !pointer->owner.Pump(TextActive(host))) {
    std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
  }
  if (pointer != nullptr) SendRecenter(host, *pointer);

  const std::uint64_t now = SDL_GetTicksNS();
  if (!(UnthrottledPresentationRequested() && host.has_os_pumped && now - host.last_os_pump_ns < kUnthrottledPumpNs)) {
    SDL_PumpEvents();
    host.has_os_pumped = true;
    host.last_os_pump_ns = now;
  }

  const std::uint32_t wake_type = g_wake_type.load();
  SDL_Event events[64];
  int count = 0;
  while ((count = SDL_PeepEvents(events, 64, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST)) > 0) {
    for (int i = 0; i < count; ++i) {
      if (events[i].type == wake_type) continue;
      HandleEvent(host, events[i], pointer.get());
    }
  }
  NotifyFlush(host);

  if (pointer != nullptr) SendRecenter(host, *pointer);
  if (host.wanted_fullscreen && SDL_GetTicksNS() - host.wanted_since_ns >= kFullscreenSettleNs) {
    host.wanted_fullscreen.reset();
    CaptureGeometry(host);
  }
  SaveWhenQuiet(host);

  const std::uint64_t first = g_first_present_ns.load(std::memory_order_relaxed);
  if (host.auto_exit_ms > 0 && !host.auto_exit_sent && first != 0 &&
      SDL_GetTicksNS() - first >= static_cast<std::uint64_t>(host.auto_exit_ms) * 1'000'000) {
    host.auto_exit_sent = true;
    host.own_quit_pending = true;
    std::fprintf(stderr, "  [window] automatic exit requested %ld ms after first present\n", host.auto_exit_ms);
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&quit);
  }

  LogPerf(host);
  return !host.quit_requested;
}

void WaitEvents(int timeout_ms) {
  if (g_initialised.load() && timeout_ms > 0) SDL_WaitEventTimeout(nullptr, timeout_ms);
}

void Wake() {
  if (!g_initialised.load()) return;
  const std::uint32_t type = g_wake_type.load();
  if (type == 0) return;
  SDL_Event event{};
  event.type = type;
  SDL_PushEvent(&event);
}

bool UnthrottledPresentationRequested() {
  const graphics::PresentModePolicy policy = graphics::CachedPresentModePolicy();
  return policy == graphics::PresentModePolicy::kUnthrottled || policy == graphics::PresentModePolicy::kImmediate;
}

bool SetPlatformEventObserver(PlatformEventObserver observer, void* context) {
  return g_observer.Set(observer, context);
}

void ClearPlatformEventObserver() { g_observer.Clear(); }

bool SetMouseLockQueryCallback(MouseLockQueryCallback callback, void* context) {
  const std::shared_ptr<PointerState> pointer = Pointer();
  return pointer != nullptr && pointer->owner.RegisterQuery(callback, context);
}

void ClearMouseLockQueryCallback() {
  if (const std::shared_ptr<PointerState> pointer = Pointer()) pointer->owner.ClearQuery();
}

void SetGameSessionActive(bool active) {
  if (const std::shared_ptr<PointerState> pointer = Pointer()) pointer->owner.SetGameSessionActive(active);
}

void PublishRobloxCursor(CursorShape shape, CursorImagePtr image) {
  if (const std::shared_ptr<PointerState> pointer = Pointer()) pointer->owner.PublishRobloxCursor(shape, std::move(image));
}

bool RequestShowTextInput(std::uint64_t generation, const TextInputArea& area, const TextInputOptions& options) {
  const std::shared_ptr<WindowTextInputOwner> owner = TextOwner();
  return owner != nullptr && owner->RequestShowTextInput(generation, area, options);
}

bool RequestHideTextInput(std::uint64_t generation) {
  const std::shared_ptr<WindowTextInputOwner> owner = TextOwner();
  return owner != nullptr && owner->RequestHideTextInput(generation);
}

void* CreateGlContext(std::uint32_t id, int major, int minor) {
  if (!g_initialised.load()) return nullptr;
  SDL_Window* window = FindWindow(id);
  if (window == nullptr) return nullptr;
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GLContext context = SDL_GL_CreateContext(window);
  if (context == nullptr) {
    std::fprintf(stderr, "  [window] OpenGL %d.%d core context required; SDL_GL_CreateContext failed: %s\n", major, minor,
                 SDL_GetError());
    return nullptr;
  }
  int got_major = 0, got_minor = 0;
  SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &got_major);
  SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &got_minor);
  std::fprintf(stderr, "  [window] OpenGL %d.%d core context created\n", got_major, got_minor);
  return context;
}

void DestroyGlContext(void* context) {
  if (context != nullptr) SDL_GL_DestroyContext(static_cast<SDL_GLContext>(context));
}

bool MakeCurrent(std::uint32_t id, void* context) {
  if (!g_initialised.load()) return false;
  if (context == nullptr) {
    if (SDL_GL_MakeCurrent(nullptr, nullptr)) return true;
    std::fprintf(stderr, "  [window] SDL_GL_MakeCurrent release failed: %s\n", SDL_GetError());
    return false;
  }
  SDL_Window* window = FindWindow(id);
  if (window == nullptr) return false;
  if (SDL_GL_MakeCurrent(window, static_cast<SDL_GLContext>(context))) return true;
  std::fprintf(stderr, "  [window] SDL_GL_MakeCurrent failed: %s\n", SDL_GetError());
  return false;
}

void* GetGLProcAddress(const char* name) {
  if (!g_initialised.load() || name == nullptr || name[0] == '\0') return nullptr;
  return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name));
}

namespace {

std::optional<TableEntry> PresentTarget(std::uint32_t id) {
  std::optional<TableEntry> entry = Lookup(id);
  if (!entry && g_trace.load(std::memory_order_relaxed)) {
    std::fprintf(stderr, "  [window] SwapBuffers skipped (window=%u)\n", id);
  }
  return entry;
}

}

bool SwapBuffers(std::uint32_t id) {
  const PresentGate::Scope scope = g_present_gate.Enter();
  if (!scope) return false;
  const std::optional<TableEntry> entry = PresentTarget(id);
  if (!entry) return false;
  if (!SDL_GL_SwapWindow(entry->window)) {
    std::fprintf(stderr, "  [window] SDL_GL_SwapWindow failed: %s\n", SDL_GetError());
    return false;
  }
  return NoteFramePresented(entry->game);
}

bool NotePresented(std::uint32_t id) {
  const PresentGate::Scope scope = g_present_gate.Enter();
  if (!scope) return false;
  const std::optional<TableEntry> entry = PresentTarget(id);
  if (!entry) return false;
  return NoteFramePresented(entry->game);
}

bool SetSwapInterval(int interval) {
  const graphics::PresentModePolicy policy = graphics::CachedPresentModePolicy();
  int wanted = graphics::ResolveSwapInterval(policy, interval);
  bool fell_back = false;
  bool ok = SDL_GL_SetSwapInterval(wanted);
  if (!ok && wanted != 1) {
    wanted = 1;
    fell_back = true;
    ok = SDL_GL_SetSwapInterval(wanted);
  }
  if (!ok) {
    std::fprintf(stderr, "  [window] SDL_GL_SetSwapInterval failed: %s\n", SDL_GetError());
    return false;
  }
  if (policy != graphics::PresentModePolicy::kHostDefault && !g_swap_logged.exchange(true)) {
    std::fprintf(stderr, "  [window] present_mode=%s swap_interval=%d%s%s\n", graphics::PresentModePolicyName(policy),
                 wanted, policy == graphics::PresentModePolicy::kMailbox ? " (OpenGL has no mailbox selection; using FIFO)" : "",
                 fell_back ? " (driver fallback)" : "");
  }
  return true;
}

bool HasPresentedFrame() { return g_presents.load(std::memory_order_relaxed) > 0; }

void Shutdown() {
  g_observer.Deactivate();
  g_present_gate.Deactivate();
  if (!g_initialised.exchange(false)) return;
  Host& host = *MainHost();
  if (g_trace.load(std::memory_order_relaxed)) std::fprintf(stderr, "  [window] shutdown\n");
  SaveNow(host);
  ReleaseGameOwners(host);
  std::unordered_map<std::uint32_t, TableEntry> windows;
  {
    const std::lock_guard lock(g_table_mutex);
    windows.swap(g_table);
  }
  g_game_id.store(0);
  for (const auto& [id, entry] : windows) SDL_DestroyWindow(entry.window);
  SDL_Quit();
  g_host.reset();
  g_state_path.clear();
}

bool IsInitialised() { return g_initialised.load(); }

}
