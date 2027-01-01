// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/loader/host_library.h"
#include "nightcap/platform/cursor.h"

namespace nightcap::darwin {

inline constexpr std::string_view kAppKitInstallName = "/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit";
inline constexpr std::string_view kQuartzCoreInstallName =
    "/System/Library/Frameworks/QuartzCore.framework/Versions/A/QuartzCore";

struct ClipboardFormat {
    std::string type;  // MIME
    std::string bytes;
};

// What the window system underneath AppKit has to provide. Coordinates are
// top-left origin pixels of the host desktop, as the host sees them.
namespace appkit {

enum class EventKind : std::uint8_t {
    kNone,
    kMouseDown,
    kMouseUp,
    kMouseMoved,
    kMouseDragged,
    kScroll,
    kKeyDown,
    kKeyUp,
    kFlagsChanged,
    kMouseEntered,
    kMouseExited,
    kWindowResized,
    kWindowMoved,
    kWindowFocus,
    kWindowBlur,
    kWindowClose,
    kWindowMinimized,
    kWindowRestored,
    kWindowFullscreen,
    kWindowWindowed,
    kWindowScale,
    kQuit,
    kWake,
    kTextEditing,
    kTextInput,
    // Ctrl+V in a focused text box, sent as the Edit menu's paste: action.
    kPaste,
    kDrop,
    kKeyboardLayout,
    // The window may be on another display or scale.
    kWindowScreen,
};

struct RawEvent {
    EventKind kind = EventKind::kNone;
    int window = 0;
    double x = 0, y = 0;
    double dx = 0, dy = 0;
    int button = 0;
    int click_count = 1;
    std::uint32_t key = 0;
    std::uint32_t modifiers = 0;
    bool repeat = false;
    bool relative = false;
    std::string text;
    std::string unmodified_text;
    int selection_start = -1;
    int selection_length = -1;
    std::vector<std::string> files;
};

struct TextInputRect {
    double x = 0, y = 0, width = 0, height = 0;
    bool operator==(const TextInputRect&) const = default;
};

struct Display {
    double x = 0, y = 0, width = 0, height = 0;
    double scale = 1;
    double refresh_hz = 60;
    std::string name;
    bool operator==(const Display&) const = default;
};

enum class Surface { kNone, kOpenGl, kVulkan };

struct WindowSpec {
    std::string title;
    int x = 0, y = 0, width = 800, height = 600;
    bool resizable = true;
    bool borderless = false;
    Surface surface = Surface::kNone;
    // Never the game window, and placed by set_frame only: a hidden drawable for a GL context with no view, or a
    // window that may become a popup.
    bool scratch = false;
    // The window this one is a popup of, or 0. A popup's position, here and in set_frame, get_frame and its move
    // events, counts from that window's top-left.
    int popup_of = 0;
    // A popup the pointer passes through.
    bool tooltip = false;
    // A popup that stays open beside its window, as a floating panel does.
    bool panel = false;
};

// The smallest and largest content the user can resize a window to. 0 is no limit.
struct SizeLimits {
    int min_width = 0, min_height = 0, max_width = 0, max_height = 0;
    bool operator==(const SizeLimits&) const = default;
};

struct FileType {
    std::string name;
    // Without dots; empty allows every file.
    std::vector<std::string> extensions;
};

struct FilePanel {
    enum class Kind : std::uint8_t { kOpen, kSave, kFolder };
    Kind kind = Kind::kOpen;
    bool many = false;
    int window = 0;
    std::string title, accept;
    std::string folder, name;
    // Without dots; empty allows every file.
    std::vector<std::string> extensions;
    // What the panel's own type menu offers, its current choice first; empty when it has none.
    std::vector<FileType> types;
};
// The paths picked; none when the user cancelled.
using FilesPicked = std::function<void(std::vector<std::string>)>;

class Backend {
public:
    virtual ~Backend() = default;
    virtual int create_window(const WindowSpec& spec) = 0;
    virtual void destroy_window(int window) = 0;
    virtual void set_title(int window, const std::string& title) = 0;
    virtual void set_frame(int window, int x, int y, int width, int height) = 0;
    virtual void get_frame(int window, int& x, int& y, int& width, int& height) = 0;
    virtual void set_size_limits(int, const SizeLimits&) {}
    // Makes a window a modal dialog of `owner`, which stays below it; 0 for none.
    virtual void set_owner(int, int) {}
    virtual void show(int window, bool visible) = 0;
    virtual void raise(int window) = 0;
    // Raises it with the activation token of the click that asked, which a desktop may need to give it the focus.
    virtual void activate(int window, const std::string& token) { (void)token, raise(window); }
    virtual void minimize(int window) = 0;
    virtual void restore(int window) = 0;
    virtual void set_fullscreen(int window, bool fullscreen) = 0;
    // NSWindow's zoom: maximized by the window system, so it keeps its title bar and edges.
    virtual void set_maximized(int, bool) {}
    virtual bool maximized(int) { return false; }
    virtual void set_bordered(int, bool) {}
    // Whether a view shown over others can let them through.
    virtual bool views_blend() { return false; }
    // The window system moves the window, or resizes it from an edge, until the button is released. For `x` and `y`, -1
    // is the left or top edge and 1 the right or bottom. False when it doesn't, and the caller sets the frame itself.
    virtual bool start_move(int) { return false; }
    virtual bool start_resize(int, int, int) { return false; }
    // 0xRRGGBB. A shadow is for a window without a title bar and shows from its next drawing; opacity is 0 to 1.
    virtual void set_title_bar(int, std::optional<std::uint32_t>) {}
    virtual void set_shadow(int, bool) {}
    virtual void set_opacity(int, double) {}
    // Window 0 selects the game window.
    virtual double window_scale(int window) = 0;
    virtual std::vector<Display> displays() = 0;
    virtual std::size_t window_display(int) { return 0; }
    virtual void mouse_position(double& x, double& y) = 0;

    virtual void poll(int timeout_ms, std::vector<RawEvent>& out) = 0;
    virtual void wake() = 0;

    virtual std::string clipboard() = 0;
    virtual void set_clipboard(const std::string& text) = 0;
    virtual void set_clipboard_image(const std::string& png) { (void)png; }
    virtual void set_clipboard_formats(const std::string& text, std::vector<ClipboardFormat> formats) {
        (void)formats;
        set_clipboard(text);
    }
    // The MIME types the clipboard holds now.
    virtual std::vector<std::string> clipboard_types() { return {}; }
    virtual std::string clipboard_data(const std::string& type) { return (void)type, std::string(); }
    // Differs after another program copies.
    virtual std::uint64_t clipboard_changes() { return 0; }
    virtual void set_cursor_visible(bool visible) = 0;
    // Shape 0 arrow, 1 text, 2 pointing hand, 3 custom (rgba is w*h*4 bytes, hot spot in pixels), 4 crosshair,
    // 5 left-right resize, 6 up-down, 7 NE-SW, 8 NW-SE, 9 not allowed, 10 move, 11 open hand,
    // 12 closed hand.
    virtual void set_cursor(int shape, const unsigned char* rgba, int width, int height, int hot_x, int hot_y) {
        (void)shape, (void)rgba, (void)width, (void)height, (void)hot_x, (void)hot_y;
    }

    // Lets a drag that just started leave the pressed window: its events then name the window under the pointer, and
    // one far outside any window when there is none. The picture is as in set_cursor. False when it can't.
    virtual bool start_window_drag(const unsigned char* rgba, int width, int height, int hot_x, int hot_y) {
        (void)rgba, (void)width, (void)height, (void)hot_x, (void)hot_y;
        return false;
    }
    virtual void accept_window_drag(bool accept) { (void)accept; }
    virtual void end_window_drag() {}

    virtual std::array<std::uint32_t, 4> key_characters(std::uint32_t mac_key) {
        (void)mac_key;
        return {};
    }
    // As graphics::DeadKeys: by Linux key code, the xkb symbols of the dead ones and of Compose.
    virtual std::map<std::uint32_t, std::array<std::uint32_t, 4>> dead_keys() { return {}; }

    // OpenGL contexts; 0 is failure. Core profile 3.2 or later.
    virtual int create_gl_context(int window, int major, int minor) = 0;
    virtual void destroy_gl_context(int context) = 0;
    virtual void make_current(int context, int window) = 0;
    virtual void swap(int window) = 0;
    virtual void set_swap_interval(int interval) = 0;
    virtual void* gl_proc(const char* name) = 0;

    // Metal: the SDL_Window of a Surface::kVulkan window, and the notice that
    // a frame was presented to it. A backend without windows has neither.
    virtual void* vulkan_window(int window) {
        (void)window;
        return nullptr;
    }
    virtual void presented(int window) { (void)window; }
    // The window's Wayland xdg-foreign handle, for parenting another process's window to it; empty when
    // the compositor offers none or the window isn't on screen.
    virtual std::string export_handle(int window) {
        (void)window;
        return {};
    }
    // A page over the game takes the pointer while it shows.
    virtual void lend_pointer(bool lent) { (void)lent; }

    // From the main thread. `picked` runs once, on any thread, maybe before this returns.
    virtual void pick_files(const FilePanel& panel, FilesPicked picked) {
        (void)panel;
        picked({});
    }

    virtual void start_text_input(int window, const TextInputRect& caret) { (void)window, (void)caret; }
    virtual void stop_text_input(int window) { (void)window; }
};

// No display: windows are bookkeeping and the caller pushes events.
class HeadlessBackend : public Backend {
public:
    struct Window;
    HeadlessBackend();
    ~HeadlessBackend() override;
    int create_window(const WindowSpec&) override;
    void destroy_window(int) override;
    void set_title(int, const std::string&) override;
    void set_frame(int, int, int, int, int) override;
    void get_frame(int, int&, int&, int&, int&) override;
    void show(int, bool) override;
    void raise(int) override;
    void minimize(int) override;
    void restore(int) override;
    void set_fullscreen(int, bool) override;
    void set_maximized(int, bool) override;
    bool maximized(int) override;
    void set_title_bar(int, std::optional<std::uint32_t>) override;
    void set_shadow(int, bool) override;
    void set_opacity(int, double) override;
    void set_size_limits(int, const SizeLimits&) override;
    void set_owner(int, int) override;
    std::vector<Display> screens{Display{0, 0, 1920, 1080, 1, 60, "Headless"}};
    std::size_t windows_on = 0;  // which of the screens
    double window_scale(int) override { return screens[windows_on].scale; }
    std::vector<Display> displays() override { return screens; }
    std::size_t window_display(int) override { return windows_on; }
    void mouse_position(double& x, double& y) override;
    void poll(int, std::vector<RawEvent>& out) override;
    void wake() override;
    std::string clipboard() override { return clipboard_; }
    void set_clipboard(const std::string& text) override { set_clipboard_formats(text, {}); }
    void set_clipboard_image(const std::string& png) override {
        set_clipboard_formats("", {});
        clipboard_image_ = png;
    }
    void set_clipboard_formats(const std::string& text, std::vector<ClipboardFormat> formats) override {
        clipboard_ = text;
        clipboard_formats_ = std::move(formats);
        clipboard_image_.clear();
        ++clipboard_writes;
    }
    std::vector<std::string> clipboard_types() override {
        std::vector<std::string> types;
        for (const ClipboardFormat& format : clipboard_formats_) types.push_back(format.type);
        return types;
    }
    std::string clipboard_data(const std::string& type) override {
        for (const ClipboardFormat& format : clipboard_formats_) {
            if (format.type == type) return format.bytes;
        }
        return {};
    }
    std::uint64_t clipboard_changes() override { return other_copies; }
    std::uint64_t other_copies = 0;
    int clipboard_writes = 0;
    const std::string& clipboard_image() const { return clipboard_image_; }
    void set_cursor_visible(bool) override {}
    struct CursorPicture {
        std::vector<unsigned char> rgba;
        int width = 0, height = 0, hot_x = 0, hot_y = 0;
    };
    void set_cursor(int shape, const unsigned char* rgba, int width, int height, int hot_x, int hot_y) override {
        cursor_shape_ = shape;
        cursor_picture_ = {{}, width, height, hot_x, hot_y};
        if (rgba != nullptr) cursor_picture_.rgba.assign(rgba, rgba + width * height * 4);
    }
    std::map<std::uint32_t, std::array<std::uint32_t, 4>> typed, dead;
    std::array<std::uint32_t, 4> key_characters(std::uint32_t mac_key) override {
        const auto found = typed.find(mac_key);
        return found != typed.end() ? found->second : std::array<std::uint32_t, 4>{};
    }
    std::map<std::uint32_t, std::array<std::uint32_t, 4>> dead_keys() override { return dead; }
    enum class WindowDrag : std::uint8_t { kNone, kAccepted, kRefused };
    WindowDrag window_drag = WindowDrag::kNone;
    bool start_window_drag(const unsigned char*, int, int, int, int) override {
        window_drag = WindowDrag::kAccepted;
        return true;
    }
    void accept_window_drag(bool accept) override {
        if (window_drag != WindowDrag::kNone) window_drag = accept ? WindowDrag::kAccepted : WindowDrag::kRefused;
    }
    void end_window_drag() override { window_drag = WindowDrag::kNone; }
    int cursor_shape() const { return cursor_shape_; }
    const CursorPicture& cursor_picture() const { return cursor_picture_; }
    void move_mouse(double x, double y) { mouse_x_ = x, mouse_y_ = y; }
    int create_gl_context(int, int, int) override { return 0; }
    void destroy_gl_context(int) override {}
    void make_current(int, int) override {}
    void swap(int) override {}
    void set_swap_interval(int) override {}
    void* gl_proc(const char*) override { return nullptr; }
    std::function<void(const FilePanel&, FilesPicked)> file_picker;
    void pick_files(const FilePanel& panel, FilesPicked picked) override {
        file_picker ? file_picker(panel, std::move(picked)) : picked({});
    }

    void start_text_input(int window, const TextInputRect& caret) override;
    void stop_text_input(int window) override;

    struct TextInputState {
        int window = 0;
        bool active = false;
        TextInputRect caret;
        int starts = 0;
        int stops = 0;
    };
    TextInputState text_input() const;

    std::optional<WindowSpec> opened(int window) const;
    bool shown(int window) const;
    struct Looks {
        std::optional<std::uint32_t> title_bar;
        bool shadow = false;
        double opacity = 1;
        SizeLimits limits{};
        int owner = 0;
    };
    Looks looks(int window) const;

    void inject(RawEvent event);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string clipboard_, clipboard_image_;
    std::vector<ClipboardFormat> clipboard_formats_;
    int cursor_shape_ = 0;
    CursorPicture cursor_picture_;
    double mouse_x_ = 0, mouse_y_ = 0;
};

// Null when the build has no SDL3 window host or it fails to initialise.
// window_state is the file the game window's geometry is kept in; empty
// keeps none. Title bar colors need `looks`, a folder the window system can read files from.
std::unique_ptr<Backend> make_sdl_backend(const std::filesystem::path& window_state = {},
                                          const std::filesystem::path& looks = {});
enum class StockCursor : std::uint8_t { kArrow, kPointer, kText };
// A standard cursor file as the client will read it; call before the client starts. Of two alike, the first counts.
bool add_stock_cursor(const std::filesystem::path& guest_png, StockCursor cursor);
// Desktop cursors in place of the standard ones. From any thread.
void set_system_cursors(bool on);
// Taps a key the game ignores after 10 minutes without input. From any thread.
void set_anti_afk(bool on);
// How the open and closed hands find the desktop's cursor theme.
void read_cursor_theme_with(CursorTheme (*read)());
// How Studio learns the desktop's double-click time in milliseconds, the first time it asks.
void read_double_click_time_with(std::optional<int> (*read)());
// A window that draws its own title bar gets no frame, and has a Mac's close, minimize and zoom buttons in it. Call
// before the client starts. `on_right` puts them at the right end instead, close last.
void use_mac_title_bar(bool on_right);
// For the loader's `replacements`: has Studio's menus name shortcuts as Ctrl+C, not with a Mac's symbols.
std::map<std::string, std::uintptr_t, std::less<>> studio_replacements();
void set_game_session_active(bool active);
// From any thread; the game window takes it on its next event pump.
void set_game_title(std::string title);
// The client remakes render targets made at an old render scale only when its
// view's size changes: each window is shown one pixel shorter on the next
// event pump, then its size again kRefitPumps pumps later. From any thread.
inline constexpr int kRefitPumps = 10;
void refit_windows();

enum class Appearance : std::uint8_t { kLight, kDark };

}  // namespace appkit

// Installs the backend AppKit draws on; call before the client starts. The
// default is a headless backend.
std::unique_ptr<appkit::Backend> set_appkit_backend(std::unique_ptr<appkit::Backend> backend);
appkit::Backend& appkit_backend();

using OpenUrlSource = std::vector<std::string> (*)();
void set_open_url_source(OpenUrlSource source);
// Paths of files to open, as a double-click in the Finder gives them.
void set_open_file_source(OpenUrlSource source);
using OpenedLinkObserver = void (*)(std::string_view origin);
void set_opened_link_observer(OpenedLinkObserver observer);
// Opens a roblox:// link in the running client, as if the system handed it over; any thread.
void open_link_in_app(std::string link, std::string_view origin);

struct AlertRequest {
    std::string message;
    std::string informative;
    std::vector<std::string> buttons;
};
using AlertHandler = std::optional<std::size_t> (*)(const AlertRequest& alert);
void set_alert_handler(AlertHandler handler);

// Shows a color picker and waits for its answer, on a thread of its own; nothing when cancelled or stopped. Colors are
// "#rrggbb", or "#aarrggbb" when the user picks the opacity too.
using ColorHandler = std::optional<std::string> (*)(const std::string& color, const std::stop_token& stop);
void set_color_handler(ColorHandler handler);

// Shows a file window where the desktop has none and waits for the paths picked, on a thread of its own; none when
// cancelled.
using FileWindowHandler = std::vector<std::string> (*)(const appkit::FilePanel& panel);
void set_file_window_handler(FileWindowHandler handler);
FileWindowHandler file_window_handler();

void set_appearance(appkit::Appearance appearance);

void reset_app_launch_for_testing();
std::vector<std::string> take_app_links_for_testing();

void request_app_quit();
// Brings the app's main window to the front, from another thread. False when the app is quitting, has no window, or
// doesn't answer within `wait`.
bool bring_app_to_front(std::chrono::milliseconds wait, std::string activation_token = {});
// True once the app was asked to quit: by Nightcap, the window or the client.
bool app_quit_asked();

loader::HostLibrary make_appkit();
loader::HostLibrary make_quartzcore();

}  // namespace nightcap::darwin
