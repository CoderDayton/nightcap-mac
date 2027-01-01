// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// AppKit's backend on Nightcap's SDL3 window host (src/window). Without the
// host in the build there is no backend and make_sdl_backend returns null.

#include "nightcap/darwin/appkit.h"

#ifdef NIGHTCAP_HAVE_WINDOW

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "appkit/ak.h"
#include "appkit/anti_afk/anti_afk.h"
#include "input/gamecontroller.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/graphics/pacing.h"
#include "nightcap/graphics/surface_commits.h"
#include "nightcap/perf/trace.h"
#if NIGHTCAP_HAVE_METAL
#include "nightcap/graphics/attached_window.h"
#include "nightcap/graphics/dead_keys.h"
#include "nightcap/graphics/window_activation.h"
#include "nightcap/graphics/window_drag.h"
#include "nightcap/graphics/window_looks.h"
#endif
#include "nightcap/overlay/input/pad_input.h"
#include "nightcap/platform/sdl/clipboard.h"
#include "nightcap/platform/display_refresh.h"
#include "nightcap/platform/input/gamepad.h"
#include "nightcap/platform/mac_keys.h"
#include "graphics/metal.h"
#include "libsystem/file_overlay.h"
#include "window/sdl_mouse.h"
#include "window/stock_cursors.h"
#include "window/window.h"

namespace nightcap::darwin::appkit {

namespace {

std::atomic<bool> g_in_game{false};
std::atomic<bool> g_anti_afk{false};
std::atomic<bool> g_system_cursors{false};
// Filled before the client starts, then only read.
window::StockCursors g_stock_cursors;

using platform::IsModifierScancode;
using platform::KeyText;
using platform::MacKeyCode;

std::uint32_t MacModifierFlags(std::uint32_t mod) {
    if (!host_displays()) return platform::MacModifierFlags(mod);
    const std::uint32_t alt_gr = (mod & SDL_KMOD_MODE) != 0 ? platform::kMacFlagRightOption : 0;
    return platform::MacModifierFlags(platform::LinuxShortcutKeymod(mod)) | alt_gr;
}

// Studio's full screen shortcut is the Mac's Control+Command+F, which F11 stands for here.
platform::KeyEvent StudioKey(platform::KeyEvent key) {
    constexpr std::uint32_t kHeld = SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT;
    if (key.scancode != SDL_SCANCODE_F11 || (key.modifiers & kHeld) != 0) return key;
    const SDL_Scancode f = SDL_GetScancodeFromKey(SDLK_F, nullptr);
    key.scancode = f != SDL_SCANCODE_UNKNOWN ? f : SDL_SCANCODE_F;
    key.modifiers |= SDL_KMOD_LCTRL | SDL_KMOD_LGUI;
    return key;
}

// UTF-8 for a code point below U+10000, control characters included.
std::string key_character_text(std::uint32_t c) {
    return c < 0x20 || c == 0x7f ? std::string(1, static_cast<char>(c)) : KeyText(c);
}

int env_int(const char* name, int fallback) {
    const char* text = std::getenv(name);
    if (text == nullptr || text[0] == '\0') return fallback;
    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    return *end == '\0' && value > 0 && value <= 16384 ? static_cast<int>(value) : fallback;
}

// What SDL reads until it answers.
struct FileDialog {
    FilesPicked picked;
    FilePanel panel;
    std::vector<std::pair<std::string, std::string>> types;
    std::vector<SDL_DialogFileFilter> filters;
};

void SDLCALL file_dialog_done(void* context, const char* const* files, int) {
    const std::unique_ptr<FileDialog> dialog(static_cast<FileDialog*>(context));
    std::vector<std::string> paths;
    if (files == nullptr) {
        std::fprintf(stderr, "[nightcap] The desktop has no file window: %s\n", SDL_GetError());
        if (const FileWindowHandler ask = file_window_handler()) {
            std::thread([ask, panel = std::move(dialog->panel), picked = std::move(dialog->picked)] {
                picked(ask(panel));
            }).detach();
            return;
        }
    } else {
        for (; *files != nullptr; ++files) paths.emplace_back(*files);
    }
    dialog->picked(std::move(paths));
}

// How long a click waited between the press and here.
void trace_click_wait(const platform::PlatformEvent& event, const RawEvent& raw) {
    perf::TraceWriter* const trace = perf::ActiveProfileTrace();
    if (trace == nullptr) return;
    const std::uint64_t now = perf::TraceClockNanos(), ticks = SDL_GetTicksNS();
    const std::uint64_t waited = ticks > event.timestamp_ns ? ticks - event.timestamp_ns : 0;
    trace->Slice(raw.kind == EventKind::kMouseDown ? "press waiting" : "release waiting", "click", now - waited, now,
                 {{"window", raw.window}, {"button", raw.button}});
}

class SdlBackend : public Backend {
public:
    ~SdlBackend() override {
        window::host::HookMouseLock(std::nullopt);
        window::host::HookEvents(std::nullopt);
        window::host::HookBeforeVisibilityChange(nullptr);
        gc::set_rumble_sink(nullptr);
        pad_.shutdown();
        for (void* context : contexts_) window::host::DropGlContext(context);
        mtl::close_layers(0);
#if NIGHTCAP_HAVE_METAL
        nightcap::graphics::CloseWindowDrags();
        panels_.clear();
        nightcap::graphics::CloseWindowLooks();
#endif
        window::host::Stop();
    }

    bool init(const std::filesystem::path& window_state, const std::filesystem::path& looks) {
        looks_ = looks;
        // A click that also brings a window into focus counts, as Qt has it on a Mac.
        if (host_displays()) SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        if (!window_state.empty()) {
            if (const Result<void> configured = window::host::PersistPlacement(window_state); !configured) {
                std::fprintf(stderr, "[nightcap] %s\n", configured.error().message.c_str());
            }
        }
        if (!window::host::Start(env_int("NIGHTCAP_WIN_WIDTH", 1280), env_int("NIGHTCAP_WIN_HEIGHT", 720),
                                 std::getenv("NIGHTCAP_WIN_TITLE"))) {
            return false;
        }
        window::host::HookEvents(window::EventHook{
            [](void* self, const platform::PlatformEvent& event) { static_cast<SdlBackend*>(self)->translate(event); },
            this});
        window::host::HookBeforeVisibilityChange(&mtl::settle_frames);
        const Result<void> pads = pad_.initialize(this, [](void* self, const platform::GamepadEvent& event) {
            gc::push(event);
            static_cast<SdlBackend*>(self)->pad_shown_.Handle(event, gc::stick_deadzone());
        });
        if (!pads)
            std::fprintf(stderr, "[nightcap] %s\n", pads.error().message.c_str());
        else
            gc::set_rumble_sink(&platform::RumbleGamepad);
        return true;
    }

    int create_window(const WindowSpec& spec) override {
        perf::TraceScope trace(perf::ActiveProfileTrace(), "create window", "window");
        window::WindowOptions options;
        options.title = spec.title;
        SDL_Point origin = spec.popup_of != 0 ? SDL_Point{0, 0} : desktop_origin();
        options.parent = id_of(spec.popup_of);
        if (spec.popup_of != 0) options.popup = spec.tooltip ? window::Popup::kTooltip : window::Popup::kMenu;
#if NIGHTCAP_HAVE_METAL
        // The window system hangs no popup from an attached window, so a panel's menus hang from the panel's owner.
        const auto over = panels_.find(spec.popup_of);
        if (over != panels_.end()) {
            options.parent = id_of(over->second.owner);
            origin = {over->second.window->x(), over->second.window->y()};
        }
        if (spec.panel && nightcap::graphics::AttachedWindow::Available(find(spec.popup_of)))
            options.popup = window::Popup::kPanel;
#endif
        options.x = spec.x + origin.x, options.y = spec.y + origin.y;
        options.width = spec.width, options.height = spec.height;
        options.resizable = spec.resizable;
        options.borderless = spec.borderless;
        options.surface = spec.surface == Surface::kOpenGl   ? window::Surface::kOpenGl
                          : spec.surface == Surface::kVulkan ? window::Surface::kVulkan
                                                             : window::Surface::kNone;
        options.scratch = spec.scratch;
        options.may_be_game = !host_displays();
        const std::uint32_t id = window::host::OpenWindow(options);
#if NIGHTCAP_HAVE_METAL
        if (host_displays() && spec.popup_of == 0) nightcap::graphics::WatchForWindowDrags(find(static_cast<int>(id)));
        const int made = static_cast<int>(id);
        if (id != 0 && over != panels_.end()) hung_[made] = origin;
        if (id != 0 && options.popup == window::Popup::kPanel) {
            Panel panel{spec.popup_of, nightcap::graphics::AttachedWindow::Open(find(made), find(spec.popup_of))};
            panel.window->Move(options.x, options.y);
            panel.window->OwnerInUse((SDL_GetWindowFlags(find(spec.popup_of)) & SDL_WINDOW_INPUT_FOCUS) != 0);
            panels_.insert_or_assign(made, std::move(panel));
        }
#endif
        trace.Arg("window", id);
        trace.Arg("over", spec.popup_of);
        trace.Arg("width", spec.width);
        trace.Arg("height", spec.height);
        if (id != 0 && (host_displays() || id == window::host::GameWindowId()) && !mouse_lock_registered_) {
            // CGAssociateMouseAndMouseCursorPosition(false) is the client's mouse lock.
            mouse_lock_registered_ = window::host::HookMouseLock(window::MouseLockHook{
                [](void*, window::MouseLock* lock) {
                    const bool locked = !mouse_associated();
                    lock->center = locked && mouse_lock_centered();
                    lock->current_position = locked && !lock->center;
                    lock->place_warps = mouse_place_warps();
                    lock->any_window = host_displays();
                    return true;
                },
                this});
        }
        return static_cast<int>(id);
    }
    void destroy_window(int window) override {
        perf::TraceScope trace(perf::ActiveProfileTrace(), "destroy window", "window");
        trace.Arg("window", window);
        if (id_of(window) == window::host::GameWindowId()) mouse_lock_registered_ = false;
        mtl::close_layers(window);
#if NIGHTCAP_HAVE_METAL
        panels_.erase(window);
        hung_.erase(window);
        nightcap::graphics::ForgetWindowLooks(find(window));
#endif
        window::host::CloseWindow(id_of(window));
    }
    void set_title(int window, const std::string& title) override {
        // The game window keeps config.yaml's title.
        if (id_of(window) == window::host::GameWindowId()) return;
        if (SDL_Window* w = find(window)) SDL_SetWindowTitle(w, title.c_str());
    }
    void set_frame(int window, int x, int y, int width, int height) override {
        SDL_Window* w = find(window);
        if (w == nullptr) return;
        perf::TraceScope trace(perf::ActiveProfileTrace(), "set window frame", "window");
        trace.Arg("window", window);
        trace.Arg("width", width);
        trace.Arg("height", height);
        // Moving a fullscreen window commits its surface.
        const nightcap::graphics::SurfaceCommits::Hold commits = nightcap::graphics::WindowSurfaceCommits().ForCommit();
        SDL_SetWindowSize(w, width, height);
#if NIGHTCAP_HAVE_METAL
        if (const auto panel = panels_.find(window); panel != panels_.end()) return panel->second.window->Move(x, y);
#endif
        const SDL_Point origin = position_origin(window);
        SDL_SetWindowPosition(w, x + origin.x, y + origin.y);
    }
    void get_frame(int window, int& x, int& y, int& width, int& height) override {
        x = y = width = height = 0;
        if (SDL_Window* w = find(window)) {
            SDL_GetWindowSize(w, &width, &height);
#if NIGHTCAP_HAVE_METAL
            if (const auto panel = panels_.find(window); panel != panels_.end()) {
                x = panel->second.window->x(), y = panel->second.window->y();
                return;
            }
#endif
            SDL_GetWindowPosition(w, &x, &y);
            const SDL_Point origin = position_origin(window);
            x -= origin.x, y -= origin.y;
        }
    }
    void set_size_limits(int window, const SizeLimits& limits) override {
        SDL_Window* w = find(window);
        if (w == nullptr) return;
        SizeLimits now;
        SDL_GetWindowMinimumSize(w, &now.min_width, &now.min_height);
        SDL_GetWindowMaximumSize(w, &now.max_width, &now.max_height);
        if (now == limits) return;
        const nightcap::graphics::SurfaceCommits::Hold commits = nightcap::graphics::WindowSurfaceCommits().ForCommit();
        // SDL refuses a maximum below the old minimum.
        SDL_SetWindowMinimumSize(w, 0, 0);
        SDL_SetWindowMaximumSize(w, limits.max_width, limits.max_height);
        SDL_SetWindowMinimumSize(w, limits.min_width, limits.min_height);
    }
    void set_owner(int window, int owner) override {
        SDL_Window* w = find(window);
        if (w == nullptr) return;
        // SDL refuses to move a modal window to another parent.
        SDL_SetWindowModal(w, false);
        if (!SDL_SetWindowParent(w, find(owner)) || (owner != 0 && !SDL_SetWindowModal(w, true)))
            std::fprintf(stderr, "[nightcap] a dialog has no owner: %s\n", SDL_GetError());
    }
    void show(int window, bool visible) override {
        perf::TraceScope trace(perf::ActiveProfileTrace(), visible ? "show window" : "hide window", "window");
        trace.Arg("window", window);
        window::host::RevealWindow(id_of(window), visible, host_displays());
        // On X11 the desktop only hears that a window is modal once it is on the screen.
        SDL_Window* const w = visible && host_displays() ? find(window) : nullptr;
        if (w != nullptr && (SDL_GetWindowFlags(w) & SDL_WINDOW_MODAL) != 0 &&
            std::string_view(SDL_GetCurrentVideoDriver()) == "x11") {
            SDL_SetWindowModal(w, false);
            SDL_SetWindowModal(w, true);
        }
#if NIGHTCAP_HAVE_METAL
        if (const auto panel = panels_.find(window); panel != panels_.end()) panel->second.window->Show(visible);
#endif
    }
    void raise(int window) override {
        if (SDL_Window* w = find(window)) SDL_RaiseWindow(w);
    }
    void activate(int window, const std::string& token) override {
#if NIGHTCAP_HAVE_METAL
        if (graphics::ActivateWindow(find(window), token)) return;
#endif
        (void)token, raise(window);
    }
    void minimize(int window) override {
        if (SDL_Window* w = find(window)) SDL_MinimizeWindow(w);
    }
    void restore(int window) override {
        if (SDL_Window* w = find(window)) SDL_RestoreWindow(w);
    }
    void set_fullscreen(int window, bool fullscreen) override {
        window::host::MakeFullscreen(id_of(window), fullscreen);
    }
    void set_maximized(int window, bool on) override {
        SDL_Window* w = find(window);
        if (w == nullptr) return;
        if (on) {
            SDL_MaximizeWindow(w);
        } else {
            SDL_RestoreWindow(w);
        }
    }
    bool maximized(int window) override {
        SDL_Window* w = find(window);
        return w != nullptr && (SDL_GetWindowFlags(w) & SDL_WINDOW_MAXIMIZED) != 0;
    }
    bool views_blend() override { return std::string_view(SDL_GetCurrentVideoDriver()) == "wayland"; }
    void set_bordered(int window, bool on) override {
        SDL_Window* const w = find(window);
        if (w == nullptr) return;
        constexpr SDL_WindowFlags kSizedByDesktop =
            SDL_WINDOW_HIDDEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED;
        int width = 0, height = 0;
        const bool keep = (SDL_GetWindowFlags(w) & kSizedByDesktop) == 0 && SDL_GetWindowSize(w, &width, &height);
        const nightcap::graphics::SurfaceCommits::Hold commits = nightcap::graphics::WindowSurfaceCommits().ForCommit();
        SDL_SetWindowBordered(w, on);
        // An open window gets the size of its frame too.
        if (keep) SDL_SyncWindow(w), SDL_SetWindowSize(w, width, height);
    }
#if NIGHTCAP_HAVE_METAL
    bool start_move(int window) override { return nightcap::graphics::MoveWindowWithPointer(find(window)); }
    bool start_resize(int window, int x, int y) override {
        return nightcap::graphics::ResizeWindowWithPointer(find(window), x, y);
    }
    void set_title_bar(int window, std::optional<std::uint32_t> rgb) override {
        nightcap::graphics::SetTitleBarColor(find(window), rgb, looks_);
    }
    std::map<std::uint32_t, std::array<std::uint32_t, 4>> dead_keys() override {
        // The Player's keys on X11 stay as SDL gives them.
        if (!host_displays() && std::string_view(SDL_GetCurrentVideoDriver()) == "x11") return {};
        SDL_Window** const windows = SDL_GetWindows(nullptr);
        SDL_Window* const any = windows != nullptr ? windows[0] : nullptr;
        SDL_free(windows);
        return nightcap::graphics::FindDeadKeys(any);
    }
    void set_shadow(int window, bool on) override { nightcap::graphics::SetWindowShadow(find(window), on); }
    bool start_window_drag(const unsigned char* rgba, int width, int height, int hot_x, int hot_y) override {
        const std::size_t size = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
        if (!nightcap::graphics::StartWindowDrag({{rgba, size}, width, height, hot_x, hot_y})) return false;
        dragged_over_ = static_cast<int>(SDL_GetWindowID(SDL_GetMouseFocus()));
        dragged_buttons_.clear();
        return true;
    }
    void accept_window_drag(bool accept) override { nightcap::graphics::AcceptWindowDrag(accept); }
    void end_window_drag() override { nightcap::graphics::CancelWindowDrag(); }
#endif
    void set_opacity(int window, double opacity) override {
        SDL_Window* w = find(window);
        // SDL leaves the change pending on the window's surface.
        if (w != nullptr && SDL_SetWindowOpacity(w, static_cast<float>(opacity))) mtl::expose_window(window);
    }
    double window_scale(int window) override {
        // Studio reads the buffer's own density.
        if (host_displays()) {
            SDL_Window* const own = find(window);
            return own != nullptr ? static_cast<double>(SDL_GetWindowPixelDensity(own)) : 1.0;
        }
        const auto id = window == 0 ? window::host::GameWindowId() : id_of(window);
        SDL_Window* w = window::host::SdlWindowOf(id);
        // SDL derives pixel density from the rounded width, so only use it to detect a 1:1 buffer.
        if (w == nullptr || SDL_GetWindowPixelDensity(w) == 1.0F) return 1.0;
        return SDL_GetWindowDisplayScale(w);
    }

    // Mac global space starts at the main display's top-left, SDL's at the desktop's: the main display goes first,
    // and every position crossing this backend is moved by the main display's origin.
    static SDL_Point desktop_origin() {
        if (!host_displays()) return {0, 0};
        SDL_Rect bounds{};
        if (!SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &bounds)) return {0, 0};
        return {bounds.x, bounds.y};
    }
    // SDL counts a popup's position from its parent.
    SDL_Point position_origin(int window) const {
        if (const auto hung = hung_.find(window); hung != hung_.end()) return hung->second;
        SDL_Window* const w = find(window);
        const bool popup = w != nullptr && (SDL_GetWindowFlags(w) & (SDL_WINDOW_POPUP_MENU | SDL_WINDOW_TOOLTIP)) != 0;
        return popup ? SDL_Point{0, 0} : desktop_origin();
    }
    static std::vector<SDL_DisplayID> display_ids() {
        int count = 0;
        SDL_DisplayID* const list = SDL_GetDisplays(&count);
        std::vector<SDL_DisplayID> ids(list, list + (list != nullptr ? count : 0));
        SDL_free(list);
        const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
        if (host_displays()) std::ranges::stable_partition(ids, [primary](SDL_DisplayID id) { return id == primary; });
        return ids;
    }
    std::size_t window_display(int window) override {
        SDL_Window* const w = find(window);
        const std::vector<SDL_DisplayID> ids = display_ids();
        const auto on = std::ranges::find(ids, w != nullptr ? SDL_GetDisplayForWindow(w) : 0);
        return on != ids.end() ? static_cast<std::size_t>(on - ids.begin()) : 0;
    }
    std::vector<Display> displays() override {
        std::vector<Display> out;
        const SDL_Point origin = desktop_origin();
        for (const SDL_DisplayID id : display_ids()) {
            SDL_Rect bounds{};
            SDL_GetDisplayBounds(id, &bounds);
            Display d;
            d.x = bounds.x - origin.x, d.y = bounds.y - origin.y, d.width = bounds.w, d.height = bounds.h;
            d.scale = static_cast<double>(SDL_GetDisplayContentScale(id));
            // As its windows report it: pixels for each unit of size, which a text size set for the desktop isn't.
            if (const SDL_DisplayMode* const mode = host_displays() ? SDL_GetDesktopDisplayMode(id) : nullptr)
                d.scale = static_cast<double>(mode->pixel_density);
            if (const platform::DisplayRefreshCapabilities refresh = platform::QuerySdlDisplayRefreshCapabilities(id);
                refresh.valid()) {
                d.refresh_hz = static_cast<double>(refresh.current_hz);
            }
            if (const char* name = SDL_GetDisplayName(id)) d.name = name;
            out.push_back(d);
        }
        if (out.empty()) out.push_back(Display{0, 0, 1920, 1080, 1, 60, ""});
        return out;
    }
    // A panel being dragged has often moved on since the window system placed the pointer in it.
    void follow_panel([[maybe_unused]] RawEvent& r) const {
#if NIGHTCAP_HAVE_METAL
        const auto panel = panels_.find(r.window);
        if (panel == panels_.end()) return;
        float x = 0, y = 0;
        panel->second.window->Pointer(x, y);
        r.x = static_cast<double>(x) - panel->second.window->x();
        r.y = static_cast<double>(y) - panel->second.window->y();
#endif
    }
    void mouse_position(double& x, double& y) override {
        float fx = 0, fy = 0;
        SDL_GetGlobalMouseState(&fx, &fy);
#if NIGHTCAP_HAVE_METAL
        // SDL doesn't know where an attached window is.
        SDL_Window* const focus = panels_.empty() ? nullptr : SDL_GetMouseFocus();
        if (const auto panel = panels_.find(focus != nullptr ? static_cast<int>(SDL_GetWindowID(focus)) : 0);
            panel != panels_.end()) {
            SDL_Point owner{};
            SDL_GetWindowPosition(find(panel->second.owner), &owner.x, &owner.y);
            panel->second.window->Pointer(fx, fy);
            fx += static_cast<float>(owner.x), fy += static_cast<float>(owner.y);
        }
#endif
        const SDL_Point origin = desktop_origin();
        fx -= static_cast<float>(origin.x), fy -= static_cast<float>(origin.y);
        if (SDL_GetMouseFocus() != nullptr) {
            pointer_x_.store(fx, std::memory_order_relaxed);
            pointer_y_.store(fy, std::memory_order_relaxed);
        } else if (!mouse_associated()) {
            if (const std::optional<ak::Point> centre = ak::key_window_centre()) {
                pointer_x_.store(static_cast<float>(centre->x), std::memory_order_relaxed);
                pointer_y_.store(static_cast<float>(centre->y), std::memory_order_relaxed);
            }
        }
        x = static_cast<double>(pointer_x_.load(std::memory_order_relaxed));
        y = static_cast<double>(pointer_y_.load(std::memory_order_relaxed));
    }

    void poll(int timeout_ms, std::vector<RawEvent>& out) override {
#if NIGHTCAP_HAVE_METAL
        // SDL doesn't wake for the drag's own events.
        if (nightcap::graphics::WindowDragStarted()) timeout_ms = std::min(timeout_ms, 4);
#endif
        window::host::AwaitEvents(timeout_ms);
        {
            const graphics::pacing::MainScope scope("publish cursor");
            const bool desktop = cursor_stock_ && g_system_cursors.load(std::memory_order_relaxed);
            window::host::ShowRobloxCursor(desktop ? *cursor_stock_ : cursor_shape_, desktop ? nullptr : cursor_image_,
                                           cursor_hidden_);
            trace_shown_cursor(desktop ? *cursor_stock_ : cursor_shape_);
        }
        out_ = &out;
        {
            const graphics::pacing::MainScope scope("SDL event pump");
            window::host::DispatchEvents();
        }
        out_ = nullptr;
#if NIGHTCAP_HAVE_METAL
        for (const auto& [id, panel] : panels_) panel.window->Settle();
        follow_drag(out);
#endif
        tap_if_idle(out);
        const graphics::pacing::MainScope scope("gc flush");
        gc::flush();
    }
    void wake() override { window::host::WakeLoop(); }

    std::string clipboard() override {
        Result<std::string> text = platform::ReadClipboardText();
        if (text) return std::move(*text);
        std::fprintf(stderr, "[nightcap] %s\n", text.error().message.c_str());
        return {};
    }
    void set_clipboard(const std::string& text) override {
        if (const Result<void> written = platform::WriteClipboardText(text); !written) {
            std::fprintf(stderr, "[nightcap] %s\n", written.error().message.c_str());
        }
    }
    void set_clipboard_image(const std::string& png) override {
        if (const Result<void> written = platform::WriteClipboardPng(png); !written) {
            std::fprintf(stderr, "[nightcap] %s\n", written.error().message.c_str());
        }
    }
    void set_clipboard_formats(const std::string& text, std::vector<ClipboardFormat> formats) override {
        std::vector<std::pair<std::string, std::string>> written;
        for (ClipboardFormat& format : formats) written.emplace_back(std::move(format.type), std::move(format.bytes));
        if (const Result<void> done = platform::WriteClipboardFormats(text, std::move(written)); !done) {
            std::fprintf(stderr, "[nightcap] %s\n", done.error().message.c_str());
        }
    }
    std::vector<std::string> clipboard_types() override { return platform::ClipboardTypes(); }
    std::string clipboard_data(const std::string& type) override {
        Result<std::string> bytes = platform::ReadClipboardFormat(type);
        if (bytes) return std::move(*bytes);
        std::fprintf(stderr, "[nightcap] %s\n", bytes.error().message.c_str());
        return {};
    }
    std::uint64_t clipboard_changes() override { return platform::ClipboardChanges(); }
    void set_cursor_visible(bool visible) override { cursor_hidden_ = !visible; }
    std::array<std::uint32_t, 4> key_characters(std::uint32_t mac_key) override {
        return platform::KeyLevelsOf(mac_key);
    }

    window::CursorImagePtr custom_cursor(const unsigned char* rgba, int width, int height, int hot_x, int hot_y) {
        const std::size_t size = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
        const auto w = static_cast<std::uint32_t>(width), h = static_cast<std::uint32_t>(height);
        const auto hx = static_cast<std::uint32_t>(std::max(hot_x, 0)),
                   hy = static_cast<std::uint32_t>(std::max(hot_y, 0));
        if (last_custom_ != nullptr && last_custom_->width == w && last_custom_->height == h &&
            last_custom_->hot_x == hx && last_custom_->hot_y == hy &&
            std::memcmp(last_custom_->rgba.data(), rgba, size) == 0) {
            return last_custom_;
        }
        auto image = std::make_shared<CursorImage>();
        image->width = w, image->height = h, image->hot_x = hx, image->hot_y = hy;
        image->rgba.assign(rgba, rgba + size);
        last_custom_ = image;
        return last_custom_;
    }

    // Records what the pointer looks like in a --profile trace, whenever it changes.
    void trace_shown_cursor(window::CursorShape shape) {
        perf::TraceWriter* const writer = perf::ActiveProfileTrace();
        if (writer == nullptr) return;
        const std::array<std::int64_t, 4> now{
            static_cast<std::int64_t>(shape), static_cast<std::int64_t>(SDL_GetWindowID(SDL_GetMouseFocus())),
            SDL_CursorVisible() ? 1 : 0, static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(SDL_GetCursor()))};
        if (now == traced_cursor_) return;
        traced_cursor_ = now;
        perf::TraceScope trace(writer, "show cursor", "cursor");
        trace.Arg("shape", now[0]);
        trace.Arg("window", now[1]);
        trace.Arg("visible", now[2]);
        trace.Arg("cursor", now[3]);
    }

    void set_cursor(int shape, const unsigned char* rgba, int width, int height, int hot_x, int hot_y) override {
        if (shape != last_cursor_kind_) {
            std::fprintf(stderr, "  [input] client cursor picture %s (%dx%d)\n", shape == 3 ? "custom" : "stock", width,
                         height);
            last_cursor_kind_ = shape;
        }
        cursor_image_.reset();
        cursor_stock_.reset();
        if (shape == 3 && rgba != nullptr && width > 0 && height > 0) {
            cursor_shape_ = window::CursorShape::kCustom;
            cursor_image_ = custom_cursor(rgba, width, height, hot_x, hot_y);
            if (cursor_image_ != matched_image_) {
                matched_image_ = cursor_image_;
                matched_stock_ = g_stock_cursors.Match(*cursor_image_);
            }
            cursor_stock_ = matched_stock_;
        } else {
            // In Backend::set_cursor's order; 3 is a custom cursor that came without pixels.
            using window::CursorShape;
            static constexpr std::array kShapes{
                CursorShape::kArrow,
                CursorShape::kText,
                CursorShape::kPointer,
                CursorShape::kArrow,
                CursorShape::kCrosshair,
                CursorShape::kResizeEastWest,
                CursorShape::kResizeNorthSouth,
                CursorShape::kResizeNeSw,
                CursorShape::kResizeNwSe,
                CursorShape::kNotAllowed,
                CursorShape::kMove,
                CursorShape::kOpenHand,
                CursorShape::kClosedHand,
            };
            const auto index = static_cast<std::size_t>(shape);
            cursor_shape_ = index < kShapes.size() ? kShapes[index] : CursorShape::kArrow;
        }
    }

    int create_gl_context(int window, int major, int minor) override {
        void* context = window::host::MakeGlContext(id_of(window), major, minor);
        if (context == nullptr) return 0;
        contexts_.push_back(context);
        return static_cast<int>(contexts_.size());
    }
    void destroy_gl_context(int context) override {
        if (context <= 0 || static_cast<std::size_t>(context) > contexts_.size()) return;
        window::host::DropGlContext(contexts_[static_cast<std::size_t>(context) - 1]);
        contexts_[static_cast<std::size_t>(context) - 1] = nullptr;
    }
    void make_current(int context, int window) override {
        void* gl = context > 0 && static_cast<std::size_t>(context) <= contexts_.size()
                       ? contexts_[static_cast<std::size_t>(context) - 1]
                       : nullptr;
        window::host::BindGlContext(id_of(window), gl);
    }
    void swap(int window) override { window::host::PresentGl(id_of(window)); }
    void set_swap_interval(int interval) override { window::host::ChooseSwapInterval(interval); }
    void* gl_proc(const char* name) override { return window::host::LookupGlProc(name); }
    void* vulkan_window(int window) override { return find(window); }
    void presented(int window) override { window::host::CountPresent(id_of(window)); }
    void lend_pointer(bool lent) override { window::host::LendPointer(lent); }
    std::string export_handle(int window) override {
        SDL_Window* sdl = find(window);
        if (sdl == nullptr) return {};
        const char* handle = SDL_GetStringProperty(SDL_GetWindowProperties(sdl),
                                                   SDL_PROP_WINDOW_WAYLAND_XDG_TOPLEVEL_EXPORT_HANDLE_STRING, nullptr);
        return handle != nullptr ? handle : "";
    }
    void pick_files(const FilePanel& panel, FilesPicked picked) override {
        using Kind = FilePanel::Kind;
        auto dialog = std::make_unique<FileDialog>();
        dialog->picked = std::move(picked);
        const auto joined = [](const std::vector<std::string>& extensions, const char* before, const char* between) {
            std::string text;
            for (const std::string& extension : extensions) text += (text.empty() ? before : between) + extension;
            return text;
        };
        dialog->panel = panel;
        std::vector<FileType>& types = dialog->panel.types;
        if (types.empty() && !panel.extensions.empty()) {
            types.push_back({joined(panel.extensions, "*.", ", *."), panel.extensions});
        }
        if (panel.kind == Kind::kOpen && !types.empty() &&
            std::ranges::none_of(types, [](const FileType& type) { return type.extensions.empty(); })) {
            types.push_back({"All files", {}});
        }
        for (const FileType& type : types) {
            dialog->types.emplace_back(type.name, type.extensions.empty() ? "*" : joined(type.extensions, "", ";"));
        }
        for (const auto& [name, pattern] : dialog->types) dialog->filters.push_back({name.c_str(), pattern.c_str()});
        const SDL_PropertiesID props = SDL_CreateProperties();
        if (panel.kind != Kind::kFolder && !dialog->filters.empty()) {
            SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, dialog->filters.data());
            SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER,
                                  static_cast<Sint64>(dialog->filters.size()));
        }
        if (SDL_Window* parent = find(panel.window)) {
            SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, parent);
        }
        // A trailing slash marks a folder.
        const std::string location =
            (panel.folder.empty() || panel.folder.ends_with('/') ? panel.folder : panel.folder + "/") + panel.name;
        if (!location.empty()) SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, location.c_str());
        if (!panel.title.empty()) SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, panel.title.c_str());
        if (!panel.accept.empty()) {
            SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_ACCEPT_STRING, panel.accept.c_str());
        }
        SDL_SetBooleanProperty(props, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, panel.many);
        const SDL_FileDialogType type = panel.kind == Kind::kSave     ? SDL_FILEDIALOG_SAVEFILE
                                        : panel.kind == Kind::kFolder ? SDL_FILEDIALOG_OPENFOLDER
                                                                      : SDL_FILEDIALOG_OPENFILE;
        SDL_ShowFileDialogWithProperties(type, file_dialog_done, dialog.release(), props);
        SDL_DestroyProperties(props);
    }
    void start_text_input(int window, const TextInputRect& caret) override {
        if (host_displays()) {
            SDL_Window* const typed_in = find(window);
            if (typed_in == nullptr) return;
            const auto whole = [](double v) { return static_cast<int>(std::lround(v)); };
            const SDL_Rect area{
                whole(caret.x), whole(caret.y), std::max(1, whole(caret.width)), std::max(1, whole(caret.height))};
            SDL_SetTextInputArea(typed_in, &area, 0);
            if (!SDL_TextInputActive(typed_in)) SDL_StartTextInput(typed_in);
            return;
        }
        if (id_of(window) != window::host::GameWindowId()) return;
        window::ImeCaret ime;
        ime.x = static_cast<int>(std::lround(caret.x));
        ime.y = static_cast<int>(std::lround(caret.y));
        ime.width = static_cast<int>(std::lround(caret.width));
        ime.height = static_cast<int>(std::lround(caret.height));
        window::host::PublishImeCaret(ime);
    }
    void stop_text_input(int window) override {
        if (host_displays()) {
            if (SDL_Window* const typed_in = find(window)) SDL_StopTextInput(typed_in);
            return;
        }
        if (id_of(window) == window::host::GameWindowId()) window::host::PublishImeCaret(std::nullopt);
    }

private:
    static std::uint32_t id_of(int window) { return window > 0 ? static_cast<std::uint32_t>(window) : 0; }
    static SDL_Window* find(int window) { return window::host::SdlWindowOf(id_of(window)); }
    static int mac_button(int button) {
        return button == SDL_BUTTON_RIGHT ? 1 : button == SDL_BUTTON_MIDDLE ? 2 : button - 1;
    }
    static int dragged_button(SDL_MouseButtonFlags held) {
        if ((held & SDL_BUTTON_LMASK) != 0) return 0;
        return (held & SDL_BUTTON_RMASK) != 0 ? 1 : mac_button(std::countr_zero(held) + 1);
    }

#if NIGHTCAP_HAVE_METAL
    // While the compositor runs a drag, its steps stand in for the pointer's events, and the releases SDL made up wait
    // for the real one.
    void follow_drag(std::vector<RawEvent>& out) {
        using Kind = nightcap::graphics::DragStep::Kind;
        const std::vector<nightcap::graphics::DragStep> steps = nightcap::graphics::TakeWindowDragSteps();
        if (steps.empty() && !nightcap::graphics::WindowDragRuns()) {
            // A drag cancelled on X11 leaves the releases held so far; SDL reports the rest.
            for (const int button : std::exchange(dragged_buttons_, {})) {
                RawEvent up;
                up.kind = EventKind::kMouseUp;
                up.window = dragged_over_;
                up.x = up.y = -32000;
                up.button = button;
                up.modifiers = MacModifierFlags(SDL_GetModState());
                out.insert(out.begin(), up);
            }
            return;
        }
        std::erase_if(out, [this](const RawEvent& event) {
            if (event.kind == EventKind::kMouseUp) dragged_buttons_.push_back(event.button);
            return event.kind == EventKind::kMouseUp || event.kind == EventKind::kMouseDragged ||
                   event.kind == EventKind::kMouseMoved;
        });
        constexpr double kOutside = -32000;
        for (const nightcap::graphics::DragStep& step : steps) {
            const bool over = step.kind == Kind::kOver || step.kind == Kind::kDropped;
            if (over) dragged_over_ = static_cast<int>(step.window);
            RawEvent event;
            event.kind = EventKind::kMouseDragged;
            event.window = dragged_over_;
            event.x = over ? step.x : kOutside, event.y = over ? step.y : kOutside;
            event.button = dragged_buttons_.empty() ? 0 : dragged_buttons_.front();
            event.modifiers = MacModifierFlags(SDL_GetModState());
            out.push_back(event);
            if (step.kind != Kind::kDropped && step.kind != Kind::kCancelled) continue;
            event.kind = EventKind::kMouseUp;
            if (dragged_buttons_.empty()) dragged_buttons_.push_back(0);
            for (const int button : std::exchange(dragged_buttons_, {})) {
                event.button = button;
                out.push_back(event);
            }
        }
    }
#endif

    void tap_if_idle(std::vector<RawEvent>& out) {
        // Studio has no idle kick.
        if (!g_anti_afk.load(std::memory_order_relaxed) || host_displays()) return;
        const auto game = static_cast<int>(window::host::GameWindowId());
        if (game != 0 && anti_afk_.Tap(SDL_GetTicksNS(), game, out)) {
            std::fprintf(stderr, "[input] anti-AFK: tapped Scroll Lock after 10 minutes without input\n");
        }
    }

    void translate(const platform::PlatformEvent& event) {
        if (out_ == nullptr) return;
        anti_afk_.Saw(event);
        RawEvent r;
        r.window = static_cast<int>(event.window_id);
        if (std::holds_alternative<platform::QuitEvent>(event.payload)) {
            r.kind = event.window_id != 0 ? EventKind::kWindowClose : EventKind::kQuit;
        } else if (const auto* resized = std::get_if<platform::WindowResizedEvent>(&event.payload)) {
            if (resized->change == platform::WindowChange::kResized) {
                r.kind = EventKind::kWindowResized;
                r.dx = resized->logical_width, r.dy = resized->logical_height;
            } else if (resized->change == platform::WindowChange::kEnterFullscreen) {
                r.kind = EventKind::kWindowFullscreen;
            } else if (resized->change == platform::WindowChange::kLeaveFullscreen) {
                r.kind = EventKind::kWindowWindowed;
            } else if (resized->change == platform::WindowChange::kExposed) {
                mtl::expose_window(r.window);
                return;
            } else if (host_displays()) {
                r.kind = EventKind::kWindowScreen;
            } else if (resized->change == platform::WindowChange::kPixelSizeChanged ||
                       resized->change == platform::WindowChange::kDisplayScaleChanged) {
                r.kind = EventKind::kWindowScale;
            } else {
                return;
            }
        } else if (const auto* moved = std::get_if<platform::WindowMovedEvent>(&event.payload)) {
#if NIGHTCAP_HAVE_METAL
            // Only `set_frame` moves an attached window.
            if (panels_.contains(r.window)) return;
#endif
            r.kind = EventKind::kWindowMoved;
            const SDL_Point origin = position_origin(r.window);
            r.x = moved->x - origin.x, r.y = moved->y - origin.y;
        } else if (const auto* minimized = std::get_if<platform::WindowMinimizedEvent>(&event.payload)) {
            r.kind = minimized->minimized ? EventKind::kWindowMinimized : EventKind::kWindowRestored;
        } else if (const auto* focus = std::get_if<platform::WindowFocusEvent>(&event.payload)) {
            r.kind = focus->focused ? EventKind::kWindowFocus : EventKind::kWindowBlur;
#if NIGHTCAP_HAVE_METAL
            for (const auto& [id, panel] : panels_) {
                if (panel.owner == r.window) panel.window->OwnerInUse(focus->focused);
            }
#endif
            // A title bar the app draws, and the clickable edges around it, change with the window's next commit.
            if (host_displays()) mtl::expose_window(r.window);
        } else if (const auto* crossing = std::get_if<platform::PointerCrossingEvent>(&event.payload)) {
            r.kind = crossing->entered ? EventKind::kMouseEntered : EventKind::kMouseExited;
        } else if (const auto* motion = std::get_if<platform::MouseMotionEvent>(&event.payload)) {
            const SDL_MouseButtonFlags held = motion->buttons & (host_displays() ? ~0U : SDL_BUTTON_LMASK);
            r.kind = held != 0 ? EventKind::kMouseDragged : EventKind::kMouseMoved;
            if (held != 0) r.button = dragged_button(held);
            r.x = static_cast<double>(motion->x), r.y = static_cast<double>(motion->y);
            if (held != 0) follow_panel(r);
            r.dx = static_cast<double>(motion->delta_x), r.dy = static_cast<double>(motion->delta_y);
            r.relative = motion->relative;
            r.modifiers = MacModifierFlags(SDL_GetModState());
        } else if (const auto* button = std::get_if<platform::MouseButtonEvent>(&event.payload)) {
            r.kind = button->pressed ? EventKind::kMouseDown : EventKind::kMouseUp;
            r.x = static_cast<double>(button->x), r.y = static_cast<double>(button->y);
            follow_panel(r);
            r.button = mac_button(button->button);
            trace_click_wait(event, r);
            r.click_count = button->clicks;
            r.relative = button->relative;
            r.modifiers = MacModifierFlags(SDL_GetModState());
            if (r.button == 0) r.modifiers &= ~platform::kMacFlagControl;
        } else if (const auto* wheel = std::get_if<platform::MouseWheelEvent>(&event.payload)) {
            r.kind = EventKind::kScroll;
            r.x = static_cast<double>(wheel->mouse_x), r.y = static_cast<double>(wheel->mouse_y);
            r.dx = -static_cast<double>(wheel->delta_x), r.dy = static_cast<double>(wheel->delta_y);
            r.relative = wheel->relative;
            r.modifiers = MacModifierFlags(SDL_GetModState());
        } else if (const auto* pressed = std::get_if<platform::KeyEvent>(&event.payload)) {
            if (host_displays() && pressed->scancode == SDL_SCANCODE_F11 && pressed->repeat) return;
            platform::KeyEvent sent = host_displays() ? StudioKey(*pressed) : *pressed;
            if (pastes_plain_text(r.window, sent)) sent.modifiers &= ~static_cast<std::uint32_t>(SDL_KMOD_SHIFT);
            const platform::KeyEvent* const key = &sent;
            const std::uint32_t scancode =
                host_displays() ? platform::LinuxShortcutScancode(key->scancode, key->modifiers) : key->scancode;
            r.key =
                !host_displays() && platform::IsStudioOnlyKey(scancode) ? platform::kNoMacKey : MacKeyCode(scancode);
            r.modifiers = MacModifierFlags(key->modifiers);
            r.repeat = key->repeat;
            if (IsModifierScancode(scancode)) {
                r.kind = EventKind::kFlagsChanged;
                if (host_displays()) r.modifiers = platform::StudioModifierKeyFlags(key->modifiers);
            } else {
                r.kind = key->pressed ? EventKind::kKeyDown : EventKind::kKeyUp;
                const bool typing = key->pressed && !host_displays() && window::host::ImeLive();
                if (platform::PastesIntoTextBox(key->scancode, key->modifiers, typing)) {
                    r.kind = EventKind::kPaste;
                } else if (const std::uint32_t c =
                               host_displays() ? platform::MacKeyCharacter(scancode, key->modifiers) : 0;
                           c != 0) {
                    r.text = r.unmodified_text = key_character_text(c);
                } else {
                    platform::KeyCharacters typed = platform::KeyCharactersFor(key->scancode, key->modifiers, typing);
                    if (!host_displays() &&
                        (key->pressed ? slash_keys_.Press(key->scancode, key->modifiers, key->repeat, typing)
                                      : slash_keys_.Release(key->scancode)))
                        r.key = MacKeyCode(SDL_SCANCODE_SLASH);
                    r.text = std::move(typed.text);
                    r.unmodified_text = std::move(typed.ignoring_modifiers);
                    if (key->pressed && text_follows(r.window, key->modifiers)) r.text.clear();
                }
            }
        } else if (const auto* drop = std::get_if<platform::DropEvent>(&event.payload)) {
            if (!host_displays()) return;
            if (drop->part == platform::DropPart::kFile) {
                dropped_.files.push_back(drop->data);
                return;
            }
            if (drop->part == platform::DropPart::kText) {
                dropped_.text += (dropped_.text.empty() ? "" : "\n") + drop->data;
                return;
            }
            r = std::exchange(dropped_, {});
            if (r.files.empty() && r.text.empty()) return;
            r.kind = EventKind::kDrop;
            r.window = static_cast<int>(event.window_id);
            r.x = static_cast<double>(drop->x), r.y = static_cast<double>(drop->y);
        } else if (const auto* typed = std::get_if<platform::TextInputEvent>(&event.payload)) {
            r.kind = EventKind::kTextInput;
            r.text = typed->text;
            if (host_displays() && join_key(r)) return;
        } else if (const auto* editing = std::get_if<platform::TextEditingEvent>(&event.payload)) {
            r.kind = EventKind::kTextEditing;
            r.text = editing->text;
            r.selection_start = editing->start;
            r.selection_length = editing->length;
        } else if (const auto* connection = std::get_if<platform::GamepadConnectionEvent>(&event.payload)) {
            pad_.handle_event({event.timestamp_ns, *connection});
            return;
        } else if (const auto* axis = std::get_if<platform::GamepadAxisEvent>(&event.payload)) {
            pad_.handle_event({event.timestamp_ns, *axis});
            return;
        } else if (const auto* pad_button = std::get_if<platform::GamepadButtonEvent>(&event.payload)) {
            pad_.handle_event({event.timestamp_ns, *pad_button});
            return;
        } else if (std::holds_alternative<platform::AudioDevicesChangedEvent>(event.payload)) {
            audio_devices_changed();
            return;
        } else if (std::holds_alternative<platform::KeyboardLayoutChangedEvent>(event.payload)) {
            if (!host_displays()) return;
            r.kind = EventKind::kKeyboardLayout;
        } else {
            return;
        }
        key_has_text_ = false;
        out_->push_back(std::move(r));
    }

    // SDL reports what a key typed right after the key; a dead key types nothing.
    static bool text_follows(int window, std::uint32_t modifiers) {
        SDL_Window* const typed_in = host_displays() ? find(window) : nullptr;
        return typed_in != nullptr && SDL_TextInputActive(typed_in) &&
               (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0;
    }
    // Ctrl+Shift+V is Studio's Paste Into, which takes only Roblox objects; for text it means paste, as on Linux.
    static bool pastes_plain_text(int window, const platform::KeyEvent& key) {
        if (!host_displays() || (key.modifiers & SDL_KMOD_SHIFT) == 0) return false;
        SDL_Window* const typed_in = find(window);
        const bool typing = typed_in != nullptr && SDL_TextInputActive(typed_in);
        return platform::PastesIntoTextBox(key.scancode, key.modifiers, typing) &&
               std::ranges::none_of(platform::ClipboardTypes(),
                                    [](const std::string& type) { return type.starts_with("application/x-roblox"); });
    }
    // Puts typed text on the key press before it, as a Mac does, so Studio sees one key.
    bool join_key(const RawEvent& typed) {
        if (key_has_text_ || out_->empty()) return false;
        RawEvent& key = out_->back();
        if (key.kind != EventKind::kKeyDown || key.window != typed.window) return false;
        if ((key.modifiers & (platform::kMacFlagCommand | platform::kMacFlagControl)) == 0) key.text = typed.text;
        key_has_text_ = true;
        return true;
    }

    std::filesystem::path looks_;
    std::vector<void*> contexts_;
    std::vector<RawEvent>* out_ = nullptr;
    bool key_has_text_ = false;
    RawEvent dropped_;  // the files and text of a drop still arriving
    int dragged_over_ = 0;
    std::vector<int> dragged_buttons_;
    platform::SdlGamepadManager pad_;
    overlay::PadReader pad_shown_;
    platform::SlashKeys slash_keys_;
    AntiAfk anti_afk_;
    window::CursorImagePtr last_custom_;
    window::CursorShape cursor_shape_ = window::CursorShape::kArrow;
    window::CursorImagePtr cursor_image_;
    std::optional<window::CursorShape> cursor_stock_;
    window::CursorImagePtr matched_image_;
    std::optional<window::CursorShape> matched_stock_;
    bool cursor_hidden_ = false;
    bool mouse_lock_registered_ = false;
#if NIGHTCAP_HAVE_METAL
    struct Panel {
        int owner;
        std::unique_ptr<nightcap::graphics::AttachedWindow> window;
    };
    std::map<int, Panel> panels_;
#endif
    // Menus opened from a panel: where the panel was in the window they hang from.
    std::map<int, SDL_Point> hung_;
    std::atomic<float> pointer_x_{0.0F};
    std::atomic<float> pointer_y_{0.0F};
    int last_cursor_kind_ = -1;
    std::array<std::int64_t, 4> traced_cursor_{-1, 0, 0, 0};
};

}  // namespace

void set_game_session_active(bool active) {
    g_in_game.store(active);
    window::host::MarkInGame(active);
}

void set_game_title(std::string title) { window::host::SetGameTitle(std::move(title)); }

void set_system_cursors(bool on) { g_system_cursors.store(on, std::memory_order_relaxed); }

void set_anti_afk(bool on) { g_anti_afk.store(on, std::memory_order_relaxed); }

void read_cursor_theme_with(CursorTheme (*read)()) { window::ReadCursorThemeWith(read); }

bool add_stock_cursor(const std::filesystem::path& guest_png, StockCursor cursor) {
    using window::CursorShape;
    static constexpr std::array kShapes{CursorShape::kArrow, CursorShape::kPointer, CursorShape::kText};
    std::string storage;
    return g_stock_cursors.Add(overlay_read_path(guest_png.c_str(), storage),
                               kShapes[static_cast<std::size_t>(cursor)]);
}

std::unique_ptr<Backend> make_sdl_backend(const std::filesystem::path& window_state,
                                          const std::filesystem::path& looks) {
    auto backend = std::make_unique<SdlBackend>();
    if (!backend->init(window_state, looks)) return nullptr;
    return backend;
}

}  // namespace nightcap::darwin::appkit

#else

namespace nightcap::darwin::appkit {
std::unique_ptr<Backend> make_sdl_backend(const std::filesystem::path&, const std::filesystem::path&) {
    return nullptr;
}
void set_system_cursors(bool) {}
void set_anti_afk(bool) {}
void read_cursor_theme_with(CursorTheme (*)()) {}
bool add_stock_cursor(const std::filesystem::path&, StockCursor) { return false; }
void set_game_session_active(bool) {}
void set_game_title(std::string) {}
}  // namespace nightcap::darwin::appkit

#endif
