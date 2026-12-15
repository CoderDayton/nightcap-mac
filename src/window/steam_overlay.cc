// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/steam_overlay.h"

#include <dlfcn.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>

namespace nightcap::window {
namespace {

// Xlib's ABI, declared here so the build needs no X11 headers; libX11 is loaded only when Steam is present.
using Display = void;
using XWindow = unsigned long;
using Atom = unsigned long;
using XBool = int;

// XKeyEvent, XButtonEvent and XMotionEvent share this layout; `detail` is the keycode, the button, or
// XMotionEvent's is_hint (0) in its first byte.
struct XInputEvent {
    int type;
    unsigned long serial;
    XBool send_event;
    Display* display;
    XWindow window;
    XWindow root;
    XWindow subwindow;
    unsigned long time;
    int x, y, x_root, y_root;
    unsigned int state;
    unsigned int detail;
    XBool same_screen;
};

struct XFocusEvent {
    int type;
    unsigned long serial;
    XBool send_event;
    Display* display;
    XWindow window;
    int mode;
    int detail;
};

struct XAnyEvent {
    int type;
    unsigned long serial;
    XBool send_event;
    Display* display;
    XWindow window;
};

union XEvent {
    int type;
    XAnyEvent any;
    XInputEvent input;
    XFocusEvent focus;
    long pad[24];
};
static_assert(sizeof(XEvent) == 192);
static_assert(offsetof(XInputEvent, time) == 56 && offsetof(XInputEvent, detail) == 84 &&
              offsetof(XInputEvent, same_screen) == 88);
static_assert(offsetof(XFocusEvent, detail) == 44);

struct XSetWindowAttributes {
    unsigned long background_pixmap, background_pixel, border_pixmap, border_pixel;
    int bit_gravity, win_gravity, backing_store;
    unsigned long backing_planes, backing_pixel;
    XBool save_under;
    long event_mask, do_not_propagate_mask;
    XBool override_redirect;
    unsigned long colormap, cursor;
};

struct XClassHint {
    char* res_name;
    char* res_class;
};

constexpr int kKeyPress = 2, kKeyRelease = 3, kButtonPress = 4, kButtonRelease = 5, kMotionNotify = 6;
constexpr int kFocusIn = 9, kFocusOut = 10;
constexpr int kNotifyNormal = 0, kNotifyNonlinear = 3;
constexpr unsigned int kShift = 1U << 0, kLock = 1U << 1, kControl = 1U << 2, kMod1 = 1U << 3, kMod2 = 1U << 4,
                       kMod4 = 1U << 6;
constexpr long kInputMask = (1L << 0) | (1L << 1) | (1L << 2) | (1L << 3) | (1L << 6);
constexpr unsigned long kOverrideRedirect = 1UL << 9, kEventMask = 1UL << 11;
constexpr int kRevertToParent = 2, kPointerRoot = 1, kRevertToPointerRoot = 1;
constexpr Atom kCardinal = 6;
// Steam's own value for an Xlib window in VulkanSteamOverlaySetWindowType.
constexpr int kSteamXlibWindow = 2;
// Evdev key codes become X11 keycodes 8 higher.
constexpr unsigned int kEvdevToX11 = 8;
constexpr int kWheelTicksPerEvent = 2;

using Predicate = XBool (*)(Display*, XEvent*, char*);

struct Match {
    XWindow window;
    unsigned long serial;
    int type;
};

XBool Matches(Display*, XEvent* event, char* arg) {
    const auto* match = reinterpret_cast<const Match*>(arg);
    return event->any.window == match->window && event->any.serial == match->serial && event->type == match->type ? 1
                                                                                                                  : 0;
}

int IgnoreErrors(Display*, void*) {
    static bool logged = false;
    if (!std::exchange(logged, true)) std::fputs("  [steam-overlay] ignored an XWayland error\n", stderr);
    return 0;
}

unsigned int ButtonMask(unsigned int button) { return button >= 1 && button <= 5 ? 1U << (7 + button) : 0; }

unsigned int XButton(std::uint8_t sdl) {
    switch (sdl) {
    case SDL_BUTTON_LEFT: return 1;
    case SDL_BUTTON_MIDDLE: return 2;
    case SDL_BUTTON_RIGHT: return 3;
    case SDL_BUTTON_X1: return 8;
    case SDL_BUTTON_X2: return 9;
    default: return 0;
    }
}

unsigned int XModifiers(SDL_Keymod mod) {
    unsigned int state = 0;
    if ((mod & SDL_KMOD_SHIFT) != 0) state |= kShift;
    if ((mod & SDL_KMOD_CAPS) != 0) state |= kLock;
    if ((mod & SDL_KMOD_CTRL) != 0) state |= kControl;
    if ((mod & SDL_KMOD_ALT) != 0) state |= kMod1;
    if ((mod & SDL_KMOD_NUM) != 0) state |= kMod2;
    if ((mod & SDL_KMOD_GUI) != 0) state |= kMod4;
    return state;
}

int Pixels(float logical, float density) { return static_cast<int>(std::lround(logical * density)); }

void Push(SteamInputBatch& batch, SteamInput input) {
    if (batch.count < batch.events.size()) batch.events[batch.count++] = input;
}

void PushWheel(SteamInputBatch& batch, const SteamPointer& pointer, int ticks, unsigned int towards, unsigned int away,
               std::uint32_t time) {
    const unsigned int button = ticks > 0 ? towards : away;
    for (int i = 0; i < std::min(std::abs(ticks), kWheelTicksPerEvent); ++i) {
        Push(batch, {SteamInput::Kind::kButtonPress, button, pointer.buttons, pointer.x, pointer.y, time});
        Push(batch, {SteamInput::Kind::kButtonRelease, button, pointer.buttons | ButtonMask(button), pointer.x,
                     pointer.y, time});
    }
}

}

SteamInputBatch ToSteamInput(const SDL_Event& event, float density, SteamPointer& pointer) {
    SteamInputBatch batch;
    const auto time = static_cast<std::uint32_t>(event.common.timestamp / 1'000'000);
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        if (event.key.raw == 0) break;
        const auto kind = event.key.down ? SteamInput::Kind::kKeyPress : SteamInput::Kind::kKeyRelease;
        Push(batch, {kind, event.key.raw + kEvdevToX11, XModifiers(event.key.mod) | pointer.buttons, pointer.x,
                     pointer.y, time});
        break;
    }
    case SDL_EVENT_MOUSE_MOTION:
        pointer.x = Pixels(event.motion.x, density);
        pointer.y = Pixels(event.motion.y, density);
        Push(batch, {SteamInput::Kind::kMotion, 0, pointer.buttons, pointer.x, pointer.y, time});
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        const unsigned int button = XButton(event.button.button);
        if (button == 0) break;
        pointer.x = Pixels(event.button.x, density);
        pointer.y = Pixels(event.button.y, density);
        const auto kind = event.button.down ? SteamInput::Kind::kButtonPress : SteamInput::Kind::kButtonRelease;
        Push(batch, {kind, button, pointer.buttons, pointer.x, pointer.y, time});
        if (event.button.down) {
            pointer.buttons |= ButtonMask(button);
        } else {
            pointer.buttons &= ~ButtonMask(button);
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        const int sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
        PushWheel(batch, pointer, sign * event.wheel.integer_y, 4, 5, time);
        PushWheel(batch, pointer, sign * event.wheel.integer_x, 7, 6, time);
        break;
    }
    default: break;
    }
    return batch;
}

struct SteamOverlayBridge::Link {
    void* x11 = nullptr;
    Display* display = nullptr;
    XWindow root = 0;
    XWindow window = 0;
    unsigned long serial = 0;

    XBool (*steam_check_if_event)(Display*, XEvent*, Predicate, char*) = nullptr;
    int (*put_back_event)(Display*, XEvent*) = nullptr;
    void (*lock_display)(Display*) = nullptr;
    void (*unlock_display)(Display*) = nullptr;
    int (*set_input_focus)(Display*, XWindow, int, unsigned long) = nullptr;
    int (*get_input_focus)(Display*, XWindow*, int*) = nullptr;
    int (*flush)(Display*) = nullptr;
    int (*destroy_window)(Display*, XWindow) = nullptr;
    int (*close_display)(Display*) = nullptr;

    // False when Steam took the event: its hook hides it from our predicate.
    bool Forward(XEvent& event) {
        event.any.display = display;
        event.any.window = window;
        event.any.send_event = 0;
        event.any.serial = ++serial;
        Match match{window, serial, event.type};
        lock_display(display);
        put_back_event(display, &event);
        unlock_display(display);
        XEvent returned{};
        return steam_check_if_event(display, &returned, &Matches, reinterpret_cast<char*>(&match)) != 0;
    }
};

std::unique_ptr<SteamOverlayBridge> SteamOverlayBridge::Open() {
    const char* display_name = std::getenv("DISPLAY");
    if (display_name == nullptr || display_name[0] == '\0') return nullptr;

    // A preloaded overlay renderer comes first in lookup order, so its XCheckIfEvent is found here.
    void* steam_check = dlsym(RTLD_DEFAULT, "XCheckIfEvent");
    Dl_info info{};
    if (steam_check == nullptr || dladdr(steam_check, &info) == 0 || info.dli_fname == nullptr ||
        std::strstr(info.dli_fname, "gameoverlayrenderer") == nullptr) {
        return nullptr;
    }

    // Global, so Steam's hook finds the real XCheckIfEvent behind it.
    void* x11 = dlopen("libX11.so.6", RTLD_NOW | RTLD_GLOBAL);
    if (x11 == nullptr) {
        std::fprintf(stderr, "  [steam-overlay] libX11 unavailable; overlay input stays off\n");
        return nullptr;
    }
    const auto load = [x11](auto& slot, const char* name) {
        slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(dlsym(x11, name));
        return slot != nullptr;
    };

    auto link = std::make_unique<Link>();
    link->x11 = x11;
    link->steam_check_if_event = reinterpret_cast<decltype(link->steam_check_if_event)>(steam_check);
    int (*init_threads)() = nullptr;
    Display* (*open_display)(const char*) = nullptr;
    XWindow (*root_window)(Display*) = nullptr;
    XWindow (*create_window)(Display*, XWindow, int, int, unsigned int, unsigned int, unsigned int, int, unsigned int,
                             void*, unsigned long, XSetWindowAttributes*) = nullptr;
    int (*set_class_hint)(Display*, XWindow, XClassHint*) = nullptr;
    int (*store_name)(Display*, XWindow, const char*) = nullptr;
    Atom (*intern_atom)(Display*, const char*, XBool) = nullptr;
    int (*change_property)(Display*, XWindow, Atom, Atom, int, int, const unsigned char*, int) = nullptr;
    int (*map_window)(Display*, XWindow) = nullptr;
    int (*(*set_error_handler)(int (*)(Display*, void*)))(Display*, void*) = nullptr;
    const bool loaded = load(init_threads, "XInitThreads") && load(open_display, "XOpenDisplay") &&
                        load(root_window, "XDefaultRootWindow") && load(create_window, "XCreateWindow") &&
                        load(set_class_hint, "XSetClassHint") && load(store_name, "XStoreName") &&
                        load(intern_atom, "XInternAtom") && load(change_property, "XChangeProperty") &&
                        load(map_window, "XMapWindow") && load(set_error_handler, "XSetErrorHandler") &&
                        load(link->put_back_event, "_XPutBackEvent") && load(link->lock_display, "XLockDisplay") &&
                        load(link->unlock_display, "XUnlockDisplay") && load(link->set_input_focus, "XSetInputFocus") &&
                        load(link->get_input_focus, "XGetInputFocus") && load(link->flush, "XFlush") &&
                        load(link->destroy_window, "XDestroyWindow") && load(link->close_display, "XCloseDisplay");
    if (!loaded) {
        std::fprintf(stderr, "  [steam-overlay] libX11 lacks a needed call; overlay input stays off\n");
        return nullptr;
    }

    init_threads();
    link->display = open_display(display_name);
    if (link->display == nullptr) {
        std::fprintf(stderr, "  [steam-overlay] XWayland display %s unreachable; overlay input stays off\n",
                     display_name);
        return nullptr;
    }
    // Xlib's default handler exits the process; nothing the stand-in window does is worth that.
    set_error_handler(&IgnoreErrors);

    XSetWindowAttributes attributes{};
    attributes.override_redirect = 1;
    attributes.event_mask = kInputMask;
    link->root = root_window(link->display);
    link->window = create_window(link->display, link->root, -1, -1, 1, 1, 0, 0, 1, nullptr,
                                 kOverrideRedirect | kEventMask, &attributes);
    if (link->window == 0) {
        link->close_display(link->display);
        return nullptr;
    }
    if (auto* set_type =
            reinterpret_cast<void (*)(std::uintptr_t, int)>(dlsym(RTLD_DEFAULT, "VulkanSteamOverlaySetWindowType"))) {
        set_type(link->window, kSteamXlibWindow);
    }

    // Steam tells games apart by this class, as on X11.
    const char* app = std::getenv("SteamAppId");
    if (app == nullptr || app[0] == '\0') app = std::getenv("SteamGameId");
    std::string name = "steam_app_" + std::string(app != nullptr && app[0] != '\0' ? app : "0");
    XClassHint hint{name.data(), name.data()};
    set_class_hint(link->display, link->window, &hint);
    store_name(link->display, link->window, name.c_str());
    const long pid = getpid();
    change_property(link->display, link->window, intern_atom(link->display, "_NET_WM_PID", 0), kCardinal, 32, 0,
                    reinterpret_cast<const unsigned char*>(&pid), 1);
    map_window(link->display, link->window);
    link->flush(link->display);

    std::fprintf(stderr, "  [steam-overlay] Wayland input bridged through XWayland window %#lx (%s)\n", link->window,
                 name.c_str());
    return std::unique_ptr<SteamOverlayBridge>(new SteamOverlayBridge(std::move(link)));
}

SteamOverlayBridge::SteamOverlayBridge(std::unique_ptr<Link> link) : link_(std::move(link)) {}

SteamOverlayBridge::~SteamOverlayBridge() {
    link_->destroy_window(link_->display, link_->window);
    link_->close_display(link_->display);
}

void SteamOverlayBridge::Focus(bool focused) {
    if (focused == focused_) return;
    focused_ = focused;
    Link& link = *link_;
    link.lock_display(link.display);
    if (focused) {
        link.set_input_focus(link.display, link.window, kRevertToParent, 0);
    } else {
        XWindow current = 0;
        int revert = 0;
        link.get_input_focus(link.display, &current, &revert);
        if (current == link.window) link.set_input_focus(link.display, kPointerRoot, kRevertToPointerRoot, 0);
    }
    link.flush(link.display);
    link.unlock_display(link.display);

    XEvent event{};
    event.focus.type = focused ? kFocusIn : kFocusOut;
    event.focus.mode = kNotifyNormal;
    event.focus.detail = kNotifyNonlinear;
    link.Forward(event);
}

bool SteamOverlayBridge::Take(const SDL_Event& event, float density) {
    const SteamInputBatch batch = ToSteamInput(event, density, pointer_);
    if (batch.count == 0) return open_;
    bool taken = false;
    for (std::size_t i = 0; i < batch.count; ++i) {
        static constexpr int kTypes[] = {kKeyPress, kKeyRelease, kButtonPress, kButtonRelease, kMotionNotify};
        const SteamInput& input = batch.events[i];
        XEvent x{};
        x.input.type = kTypes[static_cast<int>(input.kind)];
        x.input.root = link_->root;
        x.input.time = input.time_ms;
        x.input.x = x.input.x_root = input.x;
        x.input.y = x.input.y_root = input.y;
        x.input.state = input.state;
        x.input.detail = input.detail;
        x.input.same_screen = 1;
        taken = !link_->Forward(x) || taken;
    }
    // Motion alone never moves the open state, so a pointer Steam ignores can't flap it.
    if (batch.events[0].kind == SteamInput::Kind::kMotion) return taken || open_;
    open_ = taken;
    return taken;
}

}
