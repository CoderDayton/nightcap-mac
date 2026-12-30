// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/window.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <variant>

#include "nightcap/graphics/clear_popup.h"
#include "nightcap/graphics/held_cursor.h"
#include "nightcap/graphics/present_mode_policy.h"
#include "nightcap/graphics/surface_commits.h"
#include "nightcap/platform/application.h"
#include "nightcap/platform/display_refresh.h"
#include "nightcap/platform/sdl_events.h"
#include "nightcap/overlay/editor.h"
#include "nightcap/overlay/input/feed.h"
#include "nightcap/perf/memory_watch.h"
#include "nightcap/runtime/env.h"
#include "window/client_hook.h"
#include "window/gl_overlay.h"
#include "window/pan_jump_log.h"
#include "window/present_gate.h"
#include "window/sdl_mouse.h"
#include "window/state_store.h"
#include "window/steam_overlay.h"
#include "window/x11_pointer.h"

namespace nightcap::window {
namespace {

constexpr std::uint64_t kQuietSaveNs = 250'000'000;
constexpr std::uint64_t kRetrySaveNs = 1'000'000'000;
constexpr std::uint64_t kFullscreenSettleNs = 2'000'000'000;
constexpr std::uint64_t kUnthrottledPumpNs = 4'000'000;
constexpr std::uint64_t kPerfIntervalNs = 60'000'000'000;
constexpr int kMinOverlapPx = 64;

bool Enabled(const char* name) { return runtime::enabled(runtime::ProcessEnvironment(), name); }

long ParsePositive(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0') return 0;
    char* end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    return *end == '\0' && parsed > 0 ? parsed : 0;
}

using ObserverHook = ClientHook<void, const platform::PlatformEvent&>;

struct TableEntry {
    SDL_Window* window = nullptr;
    bool game = false;
};

std::uint64_t PresentedFrames();
std::uint64_t NowMs();

// Wayland and X11 show the cursor while grabbed; XWayland can't hold a
// visible cursor still, so it hides it.
struct GameMouse {
    GameMouse(SDL_Window* window, bool wayland, bool xwayland, bool gamescope)
        : mouse(window, wayland, xwayland, wayland && gamescope),
          grab(mouse, GrabClock{&PresentedFrames, &NowMs}, GrabOptions{!xwayland}) {
        if (!wayland && !xwayland) x11.emplace(window);
    }
    SdlMouse mouse;
    MouseGrab grab;
    std::optional<X11Pointer> x11;
};

struct Host {
    bool high_dpi = false;
    bool ignore_close = false;
    bool keep_hidden = false;
    long auto_exit_ms = 0;
    bool wayland = false;
    bool xwayland = false;
    std::thread::id main_thread = std::this_thread::get_id();
    std::string title;

    bool persistence_active = false;
    // gamescope scales its own fullscreen output, so the desktop window's saved placement means nothing there.
    bool gamescope = false;
    std::unique_ptr<PlacementSaver> saver;
    WindowPlacement placement;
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
    std::unique_ptr<SdlImeSink> ime_sink;
    std::shared_ptr<ImeBridge> ime;
    std::unique_ptr<platform::RelativeModeTracker> relative;
    std::unique_ptr<SteamOverlayBridge> steam;
    std::unique_ptr<OutsideCursor> outside_cursor;
    OutsideLock outside_lock;
    // The pointer as `outside_lock` found it, on XWayland.
    std::unique_ptr<graphics::HeldCursor> held_cursor;
    // Kept here as well as in the grab, which goes with the game window.
    std::optional<MouseLockHook> client_lock;

    bool quit_requested = false;
    bool own_quit_pending = false;
    bool auto_exit_sent = false;
    bool has_os_pumped = false;
    std::uint64_t last_os_pump_ns = 0;
    PanJumpLog pan_log;
    std::optional<platform::PlatformEvent> pending_motion;
    std::uint32_t held_buttons = 0;
    std::uint32_t released_early = 0;
    bool pointer_stale = false;
    bool unfocused = false;
    // A page shown over the game (LendPointer) has the pointer; nothing takes it back until it hides.
    bool pointer_lent = false;
    std::uint64_t perf_last_ns = 0;
    std::uint64_t perf_last_presents = 0;
};

std::filesystem::path g_state_path;
PresentGate g_present_gate;
ObserverHook g_observer(false);
std::mutex g_table_mutex;
std::unordered_map<std::uint32_t, TableEntry> g_table;
std::mutex g_input_mutex;
std::shared_ptr<GameMouse> g_mouse;
std::shared_ptr<ImeBridge> g_ime;
std::unique_ptr<Host> g_host;
std::atomic<bool> g_initialised{false};
std::atomic<std::uint32_t> g_game_id{0};
std::atomic<std::uint64_t> g_presents{0};
std::atomic<std::uint64_t> g_first_present_ns{0};
std::atomic<bool> g_show_request{false};
std::atomic<void (*)()> g_before_visibility{nullptr};

void BeforeVisibilityChange() {
    if (void (*const before)() = g_before_visibility.load(std::memory_order_acquire)) before();
}
std::atomic<std::uint32_t> g_wake_type{0};
std::atomic<bool> g_trace{false};
std::atomic<bool> g_swap_logged{false};

std::uint64_t PresentedFrames() { return g_presents.load(std::memory_order_relaxed); }
std::uint64_t NowMs() { return SDL_GetTicks(); }

std::shared_ptr<GameMouse> Mouse() {
    const std::lock_guard lock(g_input_mutex);
    return g_mouse;
}

std::shared_ptr<ImeBridge> Ime() {
    const std::lock_guard lock(g_input_mutex);
    return g_ime;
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

bool ImeIsLive(const Host& host) { return host.ime != nullptr && host.ime->live(); }

void NoteFullscreen(WindowPlacement& placement, bool fullscreen) {
    if (fullscreen) {
        placement.mode = WindowMode::kFullscreen;
    } else if (placement.mode == WindowMode::kFullscreen) {
        placement.mode = WindowMode::kWindowed;
    }
}

void CaptureGeometry(Host& host) {
    if (host.game_window == nullptr) return;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(host.game_window);
    const bool maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
    const bool fullscreen = host.wanted_fullscreen.value_or((flags & SDL_WINDOW_FULLSCREEN) != 0);
    if ((flags & SDL_WINDOW_FULLSCREEN) == 0 && !maximized) {
        int width = 0, height = 0;
        if (SDL_GetWindowSize(host.game_window, &width, &height) && width >= kSmallestWindow.width &&
            height >= kSmallestWindow.height) {
            host.placement.size = PixelSize{width, height};
        }
        int x = 0, y = 0;
        if (!host.wayland && SDL_GetWindowPosition(host.game_window, &x, &y))
            host.placement.position = ScreenPoint{x, y};
    }
    host.placement.mode = fullscreen  ? WindowMode::kFullscreen
                          : maximized ? WindowMode::kMaximized
                                      : WindowMode::kWindowed;
}

void WriteState(Host& host) {
    host.dirty = false;
    if (!host.persistence_active || host.game_window == nullptr || host.saver == nullptr) return;
    CaptureGeometry(host);
    host.failed = false;
    host.saver->Queue(host.placement);
}

void NoteSaveFailure(Host& host) {
    if (host.saver == nullptr) return;
    const std::optional<Error> failure = host.saver->TakeError();
    if (!failure) return;
    std::fprintf(stderr, "  [window-state] save failed: %s\n", failure->message.c_str());
    host.failed = true;
    host.failed_at_ns = SDL_GetTicksNS();
    host.dirty = true;
}

void SaveNow(Host& host) {
    if (host.persistence_active) WriteState(host);
}

void SaveSoon(Host& host) {
    if (!host.persistence_active) return;
    host.dirty = true;
    host.dirty_since_ns = SDL_GetTicksNS();
}

void SaveWhenQuiet(Host& host) {
    NoteSaveFailure(host);
    if (!host.dirty) return;
    const std::uint64_t now = SDL_GetTicksNS();
    if (now - host.dirty_since_ns < kQuietSaveNs) return;
    if (host.failed && now - host.failed_at_ns < kRetrySaveNs) return;
    WriteState(host);
}

void ShowGame(Host& host, const char* why) {
    if (host.game_window == nullptr || host.shown) return;
    if (host.keep_hidden) {
        host.shown = true;
        std::fprintf(stderr, "  [window] kept hidden\n");
        return;
    }
    BeforeVisibilityChange();
    {
        const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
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
        NoteFullscreen(host.placement, fullscreen);
        return true;
    }
    CaptureGeometry(host);
    bool changed = false;
    {
        const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
        changed = SDL_SetWindowFullscreen(host.game_window, fullscreen);
    }
    if (!changed) {
        std::fprintf(stderr, "  [fullscreen] SDL request failed: %s\n", SDL_GetError());
        return false;
    }
    std::fprintf(stderr, "  [fullscreen] %s requested state=%s\n", reason, fullscreen ? "fullscreen" : "windowed");
    host.wanted_fullscreen = fullscreen;
    host.wanted_since_ns = SDL_GetTicksNS();
    NoteFullscreen(host.placement, fullscreen);
    SaveSoon(host);
    return true;
}

bool OverlapsADisplay(const WindowPlacement& placement) {
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    if (displays == nullptr) return false;
    const ScreenPoint at = placement.position.value_or(ScreenPoint{});
    const SDL_Rect window{at.x, at.y, placement.size.width, placement.size.height};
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
    g_observer.Call(event);
}

void SendPointerAt(Host& host, float x, float y) {
    platform::MouseMotionEvent motion;
    motion.x = x;
    motion.y = y;
    motion.buttons = SDL_GetMouseState(nullptr, nullptr);
    platform::PlatformEvent event;
    event.timestamp_ns = SDL_GetTicksNS();
    event.window_id = host.game_id;
    event.payload = motion;
    g_observer.Call(event);
}

void SendRecenter(Host& host, GameMouse& mouse) {
    if (host.game_window == nullptr || !mouse.grab.TakeRecenter()) return;
    int width = 0, height = 0;
    SDL_GetWindowSize(host.game_window, &width, &height);
    SendPointerAt(host, static_cast<float>(width) / 2.0F, static_cast<float>(height) / 2.0F);
}

void ReleaseHeldButtons(Host& host) {
    if (host.held_buttons == 0) return;
    NotifyFlush(host);
    float x = 0.0F, y = 0.0F;
    SDL_GetMouseState(&x, &y);
    for (std::uint8_t button = 1; button <= 31; ++button) {
        if ((host.held_buttons & SDL_BUTTON_MASK(button)) == 0) continue;
        platform::PlatformEvent event;
        event.timestamp_ns = SDL_GetTicksNS();
        event.window_id = host.game_id;
        event.payload = platform::MouseButtonEvent{false, button, 1, x, y, false};
        g_observer.Call(event);
    }
    host.released_early |= host.held_buttons;
    host.held_buttons = 0;
}

// While Steam's overlay holds input the game has seen keys and buttons go down but never come up.
void ReleaseHeldKeys(Host& host) {
    int count = 0;
    const bool* down = SDL_GetKeyboardState(&count);
    if (down == nullptr) return;
    NotifyFlush(host);
    for (int code = 0; code < count; ++code) {
        if (!down[code]) continue;
        const auto scancode = static_cast<SDL_Scancode>(code);
        platform::PlatformEvent event;
        event.timestamp_ns = SDL_GetTicksNS();
        event.window_id = host.game_id;
        event.payload = platform::KeyEvent{
            .pressed = false,
            .repeat = false,
            .scancode = static_cast<std::uint32_t>(scancode),
            .keycode = static_cast<std::uint32_t>(SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false)),
            .modifiers = 0};
        g_observer.Call(event);
    }
}

bool IsSteamInput(std::uint32_t type) {
    return type == SDL_EVENT_KEY_DOWN || type == SDL_EVENT_KEY_UP || type == SDL_EVENT_MOUSE_MOTION ||
           type == SDL_EVENT_MOUSE_BUTTON_DOWN || type == SDL_EVENT_MOUSE_BUTTON_UP || type == SDL_EVENT_MOUSE_WHEEL;
}

bool EditorOpen() {
    const std::shared_ptr<overlay::Editor> editor = overlay::CurrentEditor();
    return editor != nullptr && editor->open();
}

void NoteLetters() {
    overlay::Letters letters{};
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const SDL_Keycode key =
            SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(overlay::kLetterScancodes[i]), SDL_KMOD_NONE, false);
        letters[i] = key < 0x80 ? static_cast<char>(key) : '\0';
    }
    if (const std::shared_ptr<overlay::Feed> feed = overlay::CurrentFeed()) {
        feed->Relabel(letters);
    } else {
        overlay::SetLetters(letters);
    }
}

void ShowMotion(float x, float y) {
    if (const std::shared_ptr<overlay::Feed> feed = overlay::CurrentFeed()) feed->Move(x, y);
}

void LetGoOfShownInput() {
    if (const std::shared_ptr<overlay::Feed> feed = overlay::CurrentFeed()) feed->ReleaseAll();
}

// The keys overlay also follows what edit mode keeps from the game, to show how it looks in use.
void ShowInput(const Host& host, const SDL_Event& event) {
    if (!IsSteamInput(event.type)) return;
    const std::shared_ptr<overlay::Feed> feed = overlay::CurrentFeed();
    if (feed == nullptr || !feed->watching()) return;
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (!event.key.repeat) {
            // A page's password field starts no text input, so every key counts as typed while one is up.
            feed->Press(static_cast<std::uint32_t>(event.key.scancode), event.key.down,
                        ImeIsLive(host) || host.pointer_lent);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: feed->Click(event.button.button, event.button.down); break;
    case SDL_EVENT_MOUSE_WHEEL: feed->Scroll(); break;
    case SDL_EVENT_MOUSE_MOTION:
        if (EditorOpen()) feed->Move(event.motion.xrel, event.motion.yrel);
        break;
    default: break;
    }
}

// The overlay gets a free, visible pointer, as if the game had lost focus.
void SteamOverlayToggled(Host& host, GameMouse* mouse, bool open) {
    std::fprintf(stderr, "  [steam-overlay] overlay %s\n", open ? "took input" : "released input");
    if (open) {
        ReleaseHeldKeys(host);
        ReleaseHeldButtons(host);
        LetGoOfShownInput();
    }
    if (mouse == nullptr) return;
    const bool applied = open ? mouse->grab.FocusLost()
                              : (host.unfocused || host.pointer_lent || EditorOpen() || mouse->grab.FocusGained());
    if (!applied) std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
}

// True when Steam's overlay took the event.
bool SteamTakes(Host& host, const SDL_Event& event, GameMouse* mouse) {
    if (host.steam == nullptr) return false;
    if (event.type == SDL_EVENT_TEXT_INPUT || event.type == SDL_EVENT_TEXT_EDITING) return host.steam->open();
    if (!IsSteamInput(event.type)) return false;
    const bool was_open = host.steam->open();
    const bool taken = host.steam->Take(event, SDL_GetWindowPixelDensity(host.game_window));
    if (host.steam->open() != was_open) SteamOverlayToggled(host, mouse, host.steam->open());
    return taken;
}

bool EditorTakesPointer(Host& host, overlay::Editor& editor, const SDL_Event& event) {
    using Kind = overlay::PointerInput::Kind;
    const bool moves = event.type == SDL_EVENT_MOUSE_MOTION;
    int width = 0, height = 0;
    if (!SDL_GetWindowSize(host.game_window, &width, &height) || width <= 0 || height <= 0) return true;
    overlay::PointerInput pointer;
    pointer.shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
    if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        pointer.kind = Kind::kScroll;
        pointer.x = event.wheel.mouse_x / static_cast<float>(width);
        pointer.y = event.wheel.mouse_y / static_cast<float>(height);
        pointer.scroll = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
        return editor.OnPointer(pointer);
    }
    pointer.x = (moves ? event.motion.x : event.button.x) / static_cast<float>(width);
    pointer.y = (moves ? event.motion.y : event.button.y) / static_cast<float>(height);
    if (moves) {
        pointer.left = (event.motion.state & SDL_BUTTON_LMASK) != 0;
        return editor.OnPointer(pointer);
    }
    pointer.kind = event.button.down ? Kind::kPress : Kind::kRelease;
    pointer.left = event.button.button == SDL_BUTTON_LEFT;
    // One still down when edit mode closes comes up in the game, which never saw it go down.
    const std::uint32_t bit = SDL_BUTTON_MASK(event.button.button);
    event.button.down ? host.released_early |= bit : host.released_early &= ~bit;
    return editor.OnPointer(pointer);
}

// True when the overlays' edit mode took the event.
bool EditorTakes(Host& host, const SDL_Event& event, GameMouse* mouse) {
    const bool text = event.type == SDL_EVENT_TEXT_INPUT || event.type == SDL_EVENT_TEXT_EDITING;
    if (!text && !IsSteamInput(event.type)) return false;
    const std::shared_ptr<overlay::Editor> editor = overlay::CurrentEditor();
    if (editor == nullptr) return false;
    const bool was_open = editor->open();
    bool taken = was_open;
    const bool is_key = event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP;
    const bool is_button = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP;
    const std::uint32_t code = is_key      ? static_cast<std::uint32_t>(event.key.scancode)
                               : is_button ? overlay::kMouseKeys + event.button.button
                                           : 0;
    const bool bound = code != 0 && code == editor->key();
    if (is_key || (is_button && bound)) {
        if ((code == SDL_SCANCODE_F11 && !bound) || (host.pointer_lent && !was_open)) return false;
        int width = 0, height = 0;
        SDL_GetWindowSizeInPixels(host.game_window, &width, &height);
        taken = editor->OnKey(
            {.scancode = code,
             .pressed = is_key ? event.key.down : event.button.down,
             .repeat = is_key && event.key.repeat,
             .modified = is_key && (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0,
             .typing = ImeIsLive(host),
             .shift = ((is_key ? event.key.mod : SDL_GetModState()) & SDL_KMOD_SHIFT) != 0,
             .scale = SDL_GetWindowDisplayScale(host.game_window),
             .height = static_cast<std::uint32_t>(std::max(height, 0))});
    } else if (was_open && !text) {
        taken = EditorTakesPointer(host, *editor, event);
    }
    if (editor->open() == was_open) return taken;
    if (was_open) {
        host.pointer_stale = true;
    } else {
        ReleaseHeldKeys(host);
        ReleaseHeldButtons(host);
    }
    if (mouse == nullptr) return taken;
    const bool applied =
        was_open ? (host.unfocused || host.pointer_lent || mouse->grab.FocusGained()) : mouse->grab.FocusLost();
    if (!applied) std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
    return taken;
}

bool IsGeometryEvent(std::uint32_t type) {
    return type == SDL_EVENT_WINDOW_MOVED || type == SDL_EVENT_WINDOW_RESIZED || type == SDL_EVENT_WINDOW_MAXIMIZED ||
           type == SDL_EVENT_WINDOW_RESTORED;
}

bool IsViewportEvent(std::uint32_t type) {
    return type == SDL_EVENT_WINDOW_RESIZED || type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
           type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED || type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
           type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN;
}

void HandleEvent(Host& host, const SDL_Event& event, GameMouse* mouse) {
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
            if (host.saver != nullptr) (void)host.saver->Drain();
        }
    }

    if (for_game && event_window != nullptr) {
        if (type == SDL_EVENT_WINDOW_FOCUS_LOST && mouse != nullptr && !mouse->grab.FocusLost()) {
            std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
        }
        if (type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            ReleaseHeldButtons(host);
            LetGoOfShownInput();
        }
        if (type == SDL_EVENT_WINDOW_FOCUS_LOST || type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
            host.unfocused = type == SDL_EVENT_WINDOW_FOCUS_LOST;
            if (host.steam != nullptr) host.steam->Focus(!host.unfocused);
        }
        const bool steam_open = host.steam != nullptr && host.steam->open();
        if (type == SDL_EVENT_WINDOW_FOCUS_GAINED && mouse != nullptr && !steam_open && !host.pointer_lent &&
            !EditorOpen() && !mouse->grab.FocusGained()) {
            std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
        }
        if (type == SDL_EVENT_WINDOW_MOUSE_ENTER && mouse != nullptr && !mouse->grab.PointerEntered()) {
            std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
        }
        if (IsGeometryEvent(type)) {
            CaptureGeometry(host);
            SaveSoon(host);
        }
        if (type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
            const bool entered = type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
            if (host.wanted_fullscreen == entered) host.wanted_fullscreen.reset();
            NoteFullscreen(host.placement, entered);
            std::fprintf(stderr, "  [fullscreen] SDL transition committed state=%s\n",
                         entered ? "fullscreen" : "windowed");
            SaveNow(host);
        }
        if (IsViewportEvent(type) && host.ime != nullptr && !host.ime->Reconcile(true)) {
            std::fprintf(stderr, "  [input] SDL text-input state update failed\n");
        }
    }

    if (type == SDL_EVENT_KEYMAP_CHANGED || (for_game && type == SDL_EVENT_WINDOW_FOCUS_GAINED)) NoteLetters();

    if (for_game && SteamTakes(host, event, mouse)) return;
    if (for_game) ShowInput(host, event);
    if (for_game && EditorTakes(host, event, mouse)) return;

    const bool key_event = type == SDL_EVENT_KEY_DOWN || type == SDL_EVENT_KEY_UP;
    if (for_game && key_event && event.key.scancode == SDL_SCANCODE_F11) {
        if (type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
            ChangeFullscreen(host, !GameIsFullscreen(host), "F11");
        }
        return;
    }

    platform::PlatformEvent out;
    const bool relative = host.relative != nullptr && host.relative->RelativeFor(event);
    if (!platform::ConvertSdlEvent(event_window != nullptr ? event_window : host.game_window, event, relative, &out)) {
        return;
    }

    if (auto* motion = std::get_if<platform::MouseMotionEvent>(&out.payload)) {
        if (for_game && event_window == host.game_window && host.unfocused) {
            host.pointer_stale = true;
            return;
        }
        if (for_game && !motion->relative && mouse != nullptr) {
            const WindowPoint moved = mouse->grab.LandingMotion(WindowPoint{motion->x, motion->y},
                                                                WindowPoint{motion->delta_x, motion->delta_y});
            motion->delta_x = moved.x;
            motion->delta_y = moved.y;
        }
        if (motion->relative && event_window != nullptr && event_window == host.outside_lock.window()) {
            const std::optional<WindowPoint> moved = host.outside_lock.Motion(
                WindowPoint{motion->x, motion->y}, WindowPoint{motion->delta_x, motion->delta_y});
            if (!moved) return;
            motion->delta_x = moved->x, motion->delta_y = moved->y;
        }
        for (const PanNote& note : host.pan_log.Feed(*motion)) std::fputs(Describe(note).c_str(), stderr);
        if (for_game && !motion->relative && mouse != nullptr) {
            const bool has_delta = motion->delta_x != 0.0F || motion->delta_y != 0.0F;
            if (mouse->grab.TakeReleaseMotion(out.timestamp_ns / 1'000'000, has_delta)) {
                motion->delta_x = 0.0F;
                motion->delta_y = 0.0F;
            }
        }
        if (for_game) ShowMotion(motion->delta_x, motion->delta_y);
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
    if (const auto* button = std::get_if<platform::MouseButtonEvent>(&out.payload);
        button != nullptr && for_game && button->button >= 1 && button->button <= 31) {
        const std::uint32_t bit = SDL_BUTTON_MASK(button->button);
        if (button->pressed) {
            if (std::exchange(host.pointer_stale, false)) SendPointerAt(host, button->x, button->y);
            host.held_buttons |= bit;
            host.released_early &= ~bit;
        } else {
            host.held_buttons &= ~bit;
            if ((std::exchange(host.released_early, host.released_early & ~bit) & bit) != 0) return;
        }
    }
    g_observer.Call(out);
    if (type == SDL_EVENT_WINDOW_FOCUS_GAINED && for_game && host.pointer_stale &&
        SDL_GetMouseFocus() == host.game_window) {
        host.pointer_stale = false;
        float x = 0.0F, y = 0.0F;
        SDL_GetMouseState(&x, &y);
        SendPointerAt(host, x, y);
    }

    if (!for_game || mouse == nullptr || host.pointer_lent) return;
    if (const auto* button = std::get_if<platform::MouseButtonEvent>(&out.payload);
        button != nullptr && button->button == SDL_BUTTON_RIGHT) {
        if (!mouse->grab.RightButton(button->pressed, WindowPoint{button->x, button->y})) {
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
    const std::optional<perf::MemoryUsage> memory = perf::read_own_memory();
    const std::uint64_t presents = PresentedFrames();
    const double seconds = static_cast<double>(now - host.perf_last_ns) / 1e9;
    const double fps = static_cast<double>(presents - host.perf_last_presents) / seconds;
    host.perf_last_ns = now;
    host.perf_last_presents = presents;
    if (!memory) return;
    std::fprintf(stderr, "  [perf] process rss_mib=%llu swap_mib=%llu threads=%llu fds=%d presents=%llu fps=%.1f\n",
                 static_cast<unsigned long long>(memory->resident_bytes >> 20),
                 static_cast<unsigned long long>(memory->swap_bytes >> 20),
                 static_cast<unsigned long long>(memory->threads), perf::count_open_descriptors(),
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
    std::shared_ptr<GameMouse> mouse;
    {
        const std::lock_guard lock(g_input_mutex);
        mouse = std::move(g_mouse);
        g_ime.reset();
    }
    if (host.ime != nullptr) host.ime->Close();
    host.ime.reset();
    host.ime_sink.reset();
    if (mouse != nullptr && mouse->x11) mouse->x11->Release();
    if (mouse != nullptr && !mouse->grab.Shutdown()) {
        std::fprintf(stderr, "  [input] SDL pointer capture shutdown failed\n");
    }
}

}

namespace host {

Result<void> PersistPlacement(const std::filesystem::path& path) {
    if (g_initialised.load()) return fail("window placement must be persisted before Start");
    if (!path.is_absolute()) return fail("window state path must be absolute: " + path.string());
    g_state_path = path.lexically_normal();
    return {};
}

bool Start(int width, int height, const char* title) {
    if (g_initialised.load()) return true;
    auto host = std::make_unique<Host>();
    host->high_dpi = Enabled("NIGHTCAP_WIN_HIGH_DPI");
    host->ignore_close = Enabled("NIGHTCAP_IGNORE_WINDOW_CLOSE");
    host->keep_hidden = Enabled("NIGHTCAP_HIDDEN_WINDOW");
    host->auto_exit_ms = ParsePositive("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS");
    const bool trace =
        Enabled("NIGHTCAP_WINDOW_TRACE") || Enabled("NIGHTCAP_TRACE_ALL") || Enabled("NIGHTCAP_FULL_TRACE");

    const PixelSize configured{width, height};
    host->placement.size = configured;
    host->placement.sized_for = configured;
    const char* gamescope = std::getenv("GAMESCOPE_WAYLAND_DISPLAY");
    host->gamescope = gamescope != nullptr && gamescope[0] != '\0';
    if (host->gamescope) host->placement.mode = WindowMode::kFullscreen;
    host->persistence_active = !g_state_path.empty() && host->auto_exit_ms == 0 && !host->gamescope;
    if (host->persistence_active) {
        host->saver = std::make_unique<PlacementSaver>(g_state_path);
        const Result<std::optional<WindowPlacement>> loaded = LoadPlacement(g_state_path);
        if (!loaded) {
            std::fprintf(stderr, "  [window-state] restore ignored: %s\n", loaded.error().message.c_str());
        } else if (*loaded) {
            const WindowPlacement saved = **loaded;
            const int fullscreen = saved.mode == WindowMode::kFullscreen ? 1 : 0;
            const int maximized = saved.mode == WindowMode::kMaximized ? 1 : 0;
            const char* position = saved.position ? "saved" : "compositor";
            host->placement = saved;
            host->placement.sized_for = configured;
            if (SavedSizeFits(saved, configured)) {
                std::fprintf(stderr, "  [window-state] restored logical=%dx%d fullscreen=%d maximized=%d position=%s\n",
                             saved.size.width, saved.size.height, fullscreen, maximized, position);
            } else {
                host->placement.size = configured;
                std::fprintf(
                    stderr,
                    "  [window-state] configured logical=%dx%d replaces saved=%dx%d fullscreen=%d maximized=%d "
                    "position=%s\n",
                    width, height, saved.size.width, saved.size.height, fullscreen, maximized, position);
            }
        }
    }
    host->title = title != nullptr && title[0] != '\0' ? title : "Roblox";

    if (const Result<void> started = platform::StartSdlApplication(); !started) {
        std::fprintf(stderr, "  [window] SDL start failed: %s\n", started.error().message.c_str());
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
    // gamescope runs the game on its own XWayland and takes WAYLAND_DISPLAY away.
    const char* wayland_display = std::getenv("WAYLAND_DISPLAY");
    host->xwayland = driver != nullptr && std::string_view(driver) == "x11" &&
                     (host->gamescope || (wayland_display != nullptr && wayland_display[0] != '\0'));
    host->relative = std::make_unique<platform::RelativeModeTracker>();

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
    const bool observer_ok = g_observer.Enable();
    if (!present_ok || !observer_ok) {
        std::fprintf(stderr, "  [window] host gates already active\n");
        Stop();
        return false;
    }
    std::fprintf(stderr, "  [window] SDL video driver=%s%s\n", driver != nullptr ? driver : "unknown",
                 g_host->xwayland ? " (XWayland)" : "");
    return true;
}

namespace {

SDL_Window* MakePanel(const WindowOptions& options, SDL_WindowFlags flags, bool wayland) {
    // Elsewhere it is a window of its own: out of the taskbar, and with nothing behind it to show through.
    if (!wayland) flags = (flags & ~static_cast<SDL_WindowFlags>(SDL_WINDOW_TRANSPARENT)) | SDL_WINDOW_UTILITY;
    const SDL_PropertiesID make = SDL_CreateProperties();
    SDL_SetNumberProperty(make, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, static_cast<Sint64>(flags));
    SDL_SetNumberProperty(make, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, options.width);
    SDL_SetNumberProperty(make, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, options.height);
    SDL_SetBooleanProperty(make, SDL_PROP_WINDOW_CREATE_WAYLAND_SURFACE_ROLE_CUSTOM_BOOLEAN, true);
    SDL_Window* const window = SDL_CreateWindowWithProperties(make);
    SDL_DestroyProperties(make);
    return window;
}

std::uint32_t OpenPopup(const WindowOptions& options, bool high_density) {
    SDL_Window* const parent = SdlWindowOf(options.parent);
    if (parent == nullptr) return 0;
    const SDL_WindowFlags flags =
        WindowFlagsFor(WindowLook{.surface = options.surface, .high_density = high_density, .popup = options.popup});
    SDL_Window* const window =
        options.popup == Popup::kPanel
            ? MakePanel(options, flags, MainHost()->wayland)
            : graphics::CreateClearPopup(parent, options.x, options.y, options.width, options.height, flags);
    if (window == nullptr) {
        std::fprintf(stderr, "  [window] a popup could not be made: %s\n", SDL_GetError());
        return 0;
    }
    const std::uint32_t id = SDL_GetWindowID(window);
    const std::lock_guard lock(g_table_mutex);
    g_table[id] = TableEntry{window, false};
    return id;
}

}

std::uint32_t OpenWindow(const WindowOptions& options) {
    if (!g_initialised.load()) return 0;
    Host& host = *MainHost();
    if (options.popup != Popup::kNone) return OpenPopup(options, host.high_dpi);
    const bool game = options.may_be_game && !options.scratch && host.game_id == 0;

    const LaunchLayout layout = game && (host.persistence_active || host.gamescope) ? LaunchLayoutFor(host.placement)
                                                                                    : LaunchLayout::kAsCreated;
    SDL_WindowFlags flags = WindowFlagsFor(WindowLook{
        .surface = options.surface,
        .game = game,
        .high_density = host.high_dpi,
        .resizable = options.resizable,
        .borderless = options.borderless,
        .fullscreen = layout == LaunchLayout::kCreateFullscreen});

    const int width = game ? host.placement.size.width : options.width;
    const int height = game ? host.placement.size.height : options.height;
    const std::string& title = game ? host.title : options.title;
    SDL_Window* window = SDL_CreateWindow(title.c_str(), width, height, flags);
    if (window == nullptr && (flags & SDL_WINDOW_OPENGL) != 0) {
        std::fprintf(stderr, "  [window] OpenGL window creation failed (%s); retrying without OpenGL\n",
                     SDL_GetError());
        flags &= ~static_cast<SDL_WindowFlags>(SDL_WINDOW_OPENGL);
        window = SDL_CreateWindow(title.c_str(), width, height, flags);
    }
    if (window == nullptr) {
        std::fprintf(stderr, "  [window] SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 0;
    }
    if (const Result<void> icon = platform::ApplySdlWindowIcon(window); !icon) {
        std::fprintf(stderr, "  [window] window icon failed: %s\n", icon.error().message.c_str());
    }
    const std::uint32_t id = SDL_GetWindowID(window);

    if (!game) {
        if (!options.scratch) SDL_SetWindowPosition(window, options.x, options.y);
        const std::lock_guard lock(g_table_mutex);
        g_table[id] = TableEntry{window, false};
        return id;
    }

    SDL_SetWindowMinimumSize(window, kSmallestWindow.width, kSmallestWindow.height);
    if (!host.placement.position) {
        SDL_SetWindowPosition(window, options.x, options.y);
    } else if (!host.wayland) {
        if (OverlapsADisplay(host.placement)) {
            SDL_SetWindowPosition(window, host.placement.position->x, host.placement.position->y);
        } else {
            std::fprintf(stderr,
                         "  [window-state] saved position is outside active displays; using compositor placement\n");
        }
    }
    if (layout == LaunchLayout::kMaximizeOnceSized) SDL_MaximizeWindow(window);

    int actual_width = 0, actual_height = 0;
    SDL_GetWindowSize(window, &actual_width, &actual_height);
    std::fprintf(stderr, "  [window] SDL3 window created (%dx%d)\n", actual_width, actual_height);
    const platform::DisplayRefreshCapabilities refresh = platform::QuerySdlDisplayRefreshCapabilities(window);
    if (refresh.valid()) {
        std::fprintf(stderr, "  [window] display refresh current=%.3f Hz modes=%zu\n",
                     static_cast<double>(refresh.current_hz), refresh.supported_hz.size());
    } else {
        std::fprintf(stderr, "  [window] display refresh unavailable\n");
    }

    host.ime_sink = std::make_unique<SdlImeSink>(window);
    host.ime = std::make_shared<ImeBridge>(*host.ime_sink);
    {
        auto mouse = std::make_shared<GameMouse>(window, host.wayland, host.xwayland, host.gamescope);
        const std::lock_guard lock(g_input_mutex);
        g_mouse = std::move(mouse);
        g_ime = host.ime;
    }
    if (host.wayland) {
        host.steam = SteamOverlayBridge::Open();
        if (host.steam != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0) {
            host.steam->Focus(true);
        }
    }
    host.game_window = window;
    host.game_id = id;
    host.shown = false;
    {
        const std::lock_guard lock(g_table_mutex);
        g_table[id] = TableEntry{window, true};
    }
    g_game_id.store(id);
    // A Wayland window appears only with its first frame, so showing it now changes nothing on
    // screen. Showing it later lets a frame reach the bare surface first, and if that frame is
    // still rendering when the surface becomes a window, wlroots compositors abort.
    if (host.wayland) {
        ShowGame(host, "before first frame");
    } else {
        std::fprintf(stderr, "  [window] hidden until first Roblox frame\n");
    }
    return id;
}

void CloseWindow(std::uint32_t id) {
    const std::optional<TableEntry> entry = Lookup(id);
    if (!entry) return;
    Host* host = MainHost();
    if (host != nullptr && host->outside_lock.window() == entry->window) host->outside_lock.Release();
    if (entry->game) {
        if (const auto editor = overlay::CurrentEditor()) editor->Close();
    }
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
                host->steam.reset();
                host->shown = false;
                host->pending_motion.reset();
                host->held_buttons = 0;
                host->released_early = 0;
                host->pointer_stale = false;
                host->unfocused = false;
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

SDL_Window* SdlWindowOf(std::uint32_t window) {
    const std::optional<TableEntry> entry = Lookup(window);
    return entry ? entry->window : nullptr;
}

std::uint32_t GameWindowId() { return g_game_id.load(); }

void RevealWindow(std::uint32_t id, bool visible, bool without_frame) {
    const std::optional<TableEntry> entry = Lookup(id);
    if (!entry) return;
    if (!entry->game) {
        if (const Host* const host = MainHost(); visible && host != nullptr && host->keep_hidden) return;
        BeforeVisibilityChange();
        const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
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
            BeforeVisibilityChange();
            const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
            SDL_HideWindow(host->game_window);
            host->shown = false;
        }
        return;
    }
    if (without_frame || AnyFramePresented()) ShowGame(*host, "on request");
}

bool MakeFullscreen(std::uint32_t id, bool fullscreen) {
    const std::optional<TableEntry> entry = Lookup(id);
    if (!entry) return false;
    if (!entry->game) {
        const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
        return SDL_SetWindowFullscreen(entry->window, fullscreen);
    }
    Host* host = MainHost();
    return host != nullptr && ChangeFullscreen(*host, fullscreen, "client request");
}

namespace {

// The focused window the client's lock holds when that isn't the game window, which the grab policy drives.
SDL_Window* WindowToLock(const Host& host) {
    SDL_Window* const focused = SDL_GetKeyboardFocus();
    if (focused == nullptr || focused == host.game_window || !host.client_lock) return nullptr;
    MouseLock lock;
    if (!host.client_lock->fn(host.client_lock->context, &lock)) return nullptr;
    return lock.any_window && (lock.center || lock.current_position) ? focused : nullptr;
}

void FollowOutsideLock(Host& host) {
    SDL_Window* const wanted = WindowToLock(host);
    if (host.xwayland && wanted != nullptr && wanted != host.outside_lock.window()) {
        host.held_cursor = graphics::HeldCursor::Take(wanted);
    }
    host.outside_lock.Follow(wanted, host.xwayland);
    if (host.outside_lock.window() == nullptr) host.held_cursor.reset();
    if (host.held_cursor != nullptr) host.held_cursor->Show(SDL_CursorVisible());
}

}

bool DispatchEvents() {
    if (!g_initialised.load()) return false;
    Host& host = *MainHost();
    const std::shared_ptr<GameMouse> mouse = Mouse();

    if (g_show_request.exchange(false, std::memory_order_acq_rel)) {
        if (host.game_window == nullptr) {
            g_show_request.store(true, std::memory_order_release);
        } else if (host.show_wanted) {
            ShowGame(host, "on first frame");
        }
    }

    if (host.ime != nullptr && !host.ime->Reconcile()) {
        std::fprintf(stderr, "  [input] SDL text-input state update failed\n");
    }
    if (mouse != nullptr && !mouse->grab.Tick()) {
        std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
    }
    if (mouse != nullptr) SendRecenter(host, *mouse);
    FollowOutsideLock(host);

    const std::uint64_t now = SDL_GetTicksNS();
    if (!(WantsUnthrottledPresents() && host.has_os_pumped && now - host.last_os_pump_ns < kUnthrottledPumpNs)) {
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
            HandleEvent(host, events[i], mouse.get());
        }
    }
    NotifyFlush(host);

    if (mouse != nullptr && !mouse->grab.Recentre()) {
        std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
    }
    if (mouse != nullptr) SendRecenter(host, *mouse);
    if (mouse != nullptr) mouse->grab.Pin();
    host.outside_lock.Pin();
    if (mouse != nullptr && mouse->x11) {
        if (const std::optional<WindowPoint> at = mouse->grab.HeldAt()) {
            mouse->x11->Hold(*at);
        } else {
            mouse->x11->Release();
        }
    }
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

void SetGameTitle(std::string title) {
    if (!g_initialised.load()) return;
    auto held = std::make_unique<std::string>(std::move(title));
    const auto apply = [](void* data) {
        const std::unique_ptr<std::string> next(static_cast<std::string*>(data));
        Host* host = MainHost();
        if (host == nullptr) return;
        host->title = next->empty() ? "Roblox" : *next;
        if (host->game_window != nullptr) SDL_SetWindowTitle(host->game_window, host->title.c_str());
    };
    // Runs on the next event pump; the call takes the string either way.
    if (SDL_RunOnMainThread(apply, held.get(), false)) held.release();
}

void LendPointer(bool lent) {
    if (!g_initialised.load()) return;
    static bool lent_tag = true;
    const auto apply = [](void* data) {
        const bool lend = data != nullptr;
        Host* host = MainHost();
        if (host == nullptr || host->pointer_lent == lend) return;
        host->pointer_lent = lend;
        std::fprintf(stderr, "  [input] pointer %s\n", lend ? "lent to a page over the game" : "back with the game");
        if (lend) {
            if (const auto editor = overlay::CurrentEditor()) editor->Close();
            ReleaseHeldKeys(*host);
            ReleaseHeldButtons(*host);
            LetGoOfShownInput();
        }
        const std::shared_ptr<GameMouse> mouse = Mouse();
        if (mouse == nullptr) return;
        const bool steam_open = host->steam != nullptr && host->steam->open();
        const bool applied =
            lend ? mouse->grab.FocusLost() : (host->unfocused || steam_open || mouse->grab.FocusGained());
        if (!applied) std::fprintf(stderr, "  [input] SDL pointer capture state update failed\n");
    };
    (void)SDL_RunOnMainThread(apply, lent ? &lent_tag : nullptr, false);
}

void AwaitEvents(int timeout_ms) {
    if (g_initialised.load() && timeout_ms > 0) SDL_WaitEventTimeout(nullptr, timeout_ms);
}

void WakeLoop() {
    if (!g_initialised.load()) return;
    const std::uint32_t type = g_wake_type.load();
    if (type == 0) return;
    SDL_Event event{};
    event.type = type;
    SDL_PushEvent(&event);
}

bool WantsUnthrottledPresents() { return graphics::IsUnthrottled(graphics::CurrentPresentModePolicy()); }

bool HookEvents(std::optional<EventHook> hook) {
    if (!hook) {
        g_observer.Detach();
        return true;
    }
    return g_observer.Attach(hook->fn, hook->context);
}

void HookBeforeVisibilityChange(void (*before)()) { g_before_visibility.store(before, std::memory_order_release); }

bool HookMouseLock(std::optional<MouseLockHook> hook) {
    const std::shared_ptr<GameMouse> mouse = Mouse();
    Host* const host = g_initialised.load() ? MainHost() : nullptr;
    if (host != nullptr) host->client_lock = hook;
    if (!hook) {
        if (mouse != nullptr) mouse->grab.DetachLockQuery();
        return true;
    }
    if (mouse == nullptr) return host != nullptr;
    return mouse->grab.AttachLockQuery(hook->fn, hook->context);
}

void MarkInGame(bool in_game) {
    if (const std::shared_ptr<GameMouse> mouse = Mouse()) mouse->grab.SetInGame(in_game);
}

// The grab policy drives the cursor over the game window. Over any other, as all of Studio's are, the shape goes
// straight to SDL.
void ShowRobloxCursor(CursorShape shape, CursorImagePtr image, bool hidden) {
    if (Host* const host = g_initialised.load() ? MainHost() : nullptr) {
        SDL_Window* const over = SDL_GetMouseFocus();
        if (over != nullptr && over != host->game_window) {
            if (host->outside_cursor == nullptr) host->outside_cursor = std::make_unique<OutsideCursor>();
            host->outside_cursor->Show(shape, image, hidden);
            return;
        }
        if (host->outside_cursor != nullptr) host->outside_cursor->Restore();
    }
    if (const std::shared_ptr<GameMouse> mouse = Mouse()) mouse->grab.ReportCursor(shape, std::move(image), hidden);
}

bool PublishImeCaret(std::optional<ImeCaret> caret) {
    const std::shared_ptr<ImeBridge> ime = Ime();
    return ime != nullptr && ime->Publish(caret);
}

bool ImeLive() {
    const Host* host = g_initialised.load() ? MainHost() : nullptr;
    return host != nullptr && ImeIsLive(*host);
}

void* MakeGlContext(std::uint32_t id, int major, int minor) {
    if (!g_initialised.load()) return nullptr;
    SDL_Window* window = SdlWindowOf(id);
    if (window == nullptr) return nullptr;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (context == nullptr) {
        std::fprintf(stderr, "  [window] OpenGL %d.%d core context required; SDL_GL_CreateContext failed: %s\n", major,
                     minor, SDL_GetError());
        return nullptr;
    }
    int got_major = 0, got_minor = 0;
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &got_major);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &got_minor);
    std::fprintf(stderr, "  [window] OpenGL %d.%d core context created\n", got_major, got_minor);
    return context;
}

void DropGlContext(void* context) {
    if (context != nullptr) SDL_GL_DestroyContext(static_cast<SDL_GLContext>(context));
}

bool BindGlContext(std::uint32_t id, void* context) {
    if (!g_initialised.load()) return false;
    if (context == nullptr) {
        if (SDL_GL_MakeCurrent(nullptr, nullptr)) return true;
        std::fprintf(stderr, "  [window] SDL_GL_MakeCurrent release failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_Window* window = SdlWindowOf(id);
    if (window == nullptr) return false;
    if (SDL_GL_MakeCurrent(window, static_cast<SDL_GLContext>(context))) return true;
    std::fprintf(stderr, "  [window] SDL_GL_MakeCurrent failed: %s\n", SDL_GetError());
    return false;
}

void* LookupGlProc(const char* name) {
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

bool PresentGl(std::uint32_t id) {
    const PresentGate::Scope scope = g_present_gate.Enter();
    if (!scope) return false;
    const std::optional<TableEntry> entry = PresentTarget(id);
    if (!entry) return false;
    const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForPresent();
    if (entry->game) DrawGlOverlay(entry->window);
    if (!SDL_GL_SwapWindow(entry->window)) {
        std::fprintf(stderr, "  [window] SDL_GL_SwapWindow failed: %s\n", SDL_GetError());
        return false;
    }
    return NoteFramePresented(entry->game);
}

bool CountPresent(std::uint32_t id) {
    const PresentGate::Scope scope = g_present_gate.Enter();
    if (!scope) return false;
    const std::optional<TableEntry> entry = PresentTarget(id);
    if (!entry) return false;
    return NoteFramePresented(entry->game);
}

bool ChooseSwapInterval(int) {
    const graphics::PresentModePolicy policy = graphics::CurrentPresentModePolicy();
    int wanted = graphics::SwapIntervalFor(policy);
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
    if (!g_swap_logged.exchange(true)) {
        std::fprintf(
            stderr, "  [window] present_mode=%s swap_interval=%d%s%s\n", graphics::PresentModePolicyName(policy),
            wanted,
            policy == graphics::PresentModePolicy::kMailbox ? " (OpenGL has no mailbox selection; using FIFO)" : "",
            fell_back ? " (driver fallback)" : "");
    }
    return true;
}

bool AnyFramePresented() { return g_presents.load(std::memory_order_relaxed) > 0; }

void Stop() {
    g_observer.Disable();
    g_present_gate.Deactivate();
    if (!g_initialised.exchange(false)) return;
    Host& host = *MainHost();
    if (g_trace.load(std::memory_order_relaxed)) std::fprintf(stderr, "  [window] shutdown\n");
    SaveNow(host);
    host.held_cursor.reset();
    host.outside_lock.Release();
    ReleaseGameOwners(host);
    if (host.saver != nullptr) {
        if (const Result<void> drained = host.saver->Drain(); !drained) {
            std::fprintf(stderr, "  [window-state] save failed: %s\n", drained.error().message.c_str());
        }
        host.saver.reset();
    }
    std::unordered_map<std::uint32_t, TableEntry> windows;
    {
        const std::lock_guard lock(g_table_mutex);
        windows.swap(g_table);
    }
    g_game_id.store(0);
    for (const auto& [id, entry] : windows) SDL_DestroyWindow(entry.window);
    host.relative.reset();
    host.outside_cursor.reset();
    platform::StopSdlApplication();
    g_host.reset();
    g_state_path.clear();
}

bool Running() { return g_initialised.load(); }

}

}
