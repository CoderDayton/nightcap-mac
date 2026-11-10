// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// The SDL3 window system under AppKit. Without SDL3 in the build there is no
// backend and make_sdl_backend returns null.

#include "nightcap/darwin/appkit.h"

#ifdef NIGHTCAP_HAVE_SDL3

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>

#include "../gamecontroller.h"
#include "nightcap/darwin/coreaudio.h"
#include "nightcap/platform/gamepad.h"

namespace nightcap::darwin::appkit {

namespace {

constexpr std::uint32_t kFlagCaps = 1u << 16, kFlagShift = 1u << 17, kFlagControl = 1u << 18, kFlagOption = 1u << 19,
                        kFlagCommand = 1u << 20;

std::uint32_t mac_modifiers(SDL_Keymod mods) {
  std::uint32_t flags = 0;
  if ((mods & SDL_KMOD_SHIFT) != 0) flags |= kFlagShift;
  if ((mods & SDL_KMOD_CTRL) != 0) flags |= kFlagControl;
  if ((mods & SDL_KMOD_ALT) != 0) flags |= kFlagOption;
  if ((mods & SDL_KMOD_GUI) != 0) flags |= kFlagCommand;
  if ((mods & SDL_KMOD_CAPS) != 0) flags |= kFlagCaps;
  return flags;
}

constexpr std::uint8_t kLetters[26] = {0, 11, 8, 2, 14, 3, 5, 4, 34, 38, 40, 37, 46, 45, 31, 35, 12, 15, 1, 17, 32, 9, 13, 7, 16, 6};
constexpr std::uint8_t kDigits[10] = {18, 19, 20, 21, 23, 22, 26, 28, 25, 29};
constexpr std::uint8_t kFunction[12] = {122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111};
constexpr std::uint8_t kKeypadDigits[10] = {82, 83, 84, 85, 86, 87, 88, 89, 91, 92};

bool is_modifier_key(SDL_Scancode code) { return code >= SDL_SCANCODE_LCTRL && code <= SDL_SCANCODE_RGUI; }

std::uint32_t mac_key(SDL_Scancode code) {
  if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) return kLetters[code - SDL_SCANCODE_A];
  if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_9) return kDigits[code - SDL_SCANCODE_1];
  if (code == SDL_SCANCODE_0) return kDigits[9];
  if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12) return kFunction[code - SDL_SCANCODE_F1];
  if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_9) return kKeypadDigits[code - SDL_SCANCODE_KP_1 + 1];
  switch (code) {
    case SDL_SCANCODE_KP_0: return kKeypadDigits[0];
    case SDL_SCANCODE_RETURN: return 36;
    case SDL_SCANCODE_ESCAPE: return 53;
    case SDL_SCANCODE_BACKSPACE: return 51;
    case SDL_SCANCODE_TAB: return 48;
    case SDL_SCANCODE_SPACE: return 49;
    case SDL_SCANCODE_MINUS: return 27;
    case SDL_SCANCODE_EQUALS: return 24;
    case SDL_SCANCODE_LEFTBRACKET: return 33;
    case SDL_SCANCODE_RIGHTBRACKET: return 30;
    case SDL_SCANCODE_BACKSLASH: return 42;
    case SDL_SCANCODE_SEMICOLON: return 41;
    case SDL_SCANCODE_APOSTROPHE: return 39;
    case SDL_SCANCODE_GRAVE: return 50;
    case SDL_SCANCODE_COMMA: return 43;
    case SDL_SCANCODE_PERIOD: return 47;
    case SDL_SCANCODE_SLASH: return 44;
    case SDL_SCANCODE_CAPSLOCK: return 57;
    case SDL_SCANCODE_HOME: return 115;
    case SDL_SCANCODE_PAGEUP: return 116;
    case SDL_SCANCODE_DELETE: return 117;
    case SDL_SCANCODE_END: return 119;
    case SDL_SCANCODE_PAGEDOWN: return 121;
    case SDL_SCANCODE_RIGHT: return 124;
    case SDL_SCANCODE_LEFT: return 123;
    case SDL_SCANCODE_DOWN: return 125;
    case SDL_SCANCODE_UP: return 126;
    case SDL_SCANCODE_KP_DIVIDE: return 75;
    case SDL_SCANCODE_KP_MULTIPLY: return 67;
    case SDL_SCANCODE_KP_MINUS: return 78;
    case SDL_SCANCODE_KP_PLUS: return 69;
    case SDL_SCANCODE_KP_ENTER: return 76;
    case SDL_SCANCODE_KP_PERIOD: return 65;
    case SDL_SCANCODE_KP_EQUALS: return 81;
    case SDL_SCANCODE_LCTRL: return 59;
    case SDL_SCANCODE_RCTRL: return 62;
    case SDL_SCANCODE_LSHIFT: return 56;
    case SDL_SCANCODE_RSHIFT: return 60;
    case SDL_SCANCODE_LALT: return 58;
    case SDL_SCANCODE_RALT: return 61;
    case SDL_SCANCODE_LGUI: return 55;
    case SDL_SCANCODE_RGUI: return 54;
    default: return 0xff;
  }
}

std::string utf8_of(SDL_Keycode key) {
  std::string out;
  if (key < 0x20 || key == 0x7f) return out;
  if (key < 0x80) {
    out.push_back(static_cast<char>(key));
  } else if (key < 0x800) {
    out.push_back(static_cast<char>(0xc0 | key >> 6));
    out.push_back(static_cast<char>(0x80 | (key & 0x3f)));
  } else if (key < 0x10000) {
    out.push_back(static_cast<char>(0xe0 | key >> 12));
    out.push_back(static_cast<char>(0x80 | (key >> 6 & 0x3f)));
    out.push_back(static_cast<char>(0x80 | (key & 0x3f)));
  }
  return out;
}

class SdlBackend : public Backend {
 public:
  ~SdlBackend() override {
    pad_.shutdown();
    SDL_SetCursor(nullptr);
    for (auto& entry : custom_cursors_) SDL_DestroyCursor(entry.second);
    for (SDL_Cursor* cursor : system_cursors_) {
      if (cursor != nullptr) SDL_DestroyCursor(cursor);
    }
    SDL_Quit();
  }

  bool init() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
      std::fprintf(stderr, "[nightcap] SDL_Init failed: %s\n", SDL_GetError());
      return false;
    }
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    // SDL unloads GL with its last GL window; this reference keeps the driver
    // mapped for the client's GL calls after its window closes.
    if (!SDL_GL_LoadLibrary(nullptr)) std::fprintf(stderr, "[nightcap] SDL_GL_LoadLibrary failed: %s\n", SDL_GetError());
    const Result<void> pads = pad_.initialize(nullptr, [](void*, const platform::GamepadEvent& event) { gc::push(event); });
    if (!pads) std::fprintf(stderr, "[nightcap] %s\n", pads.error().message.c_str());
    return true;
  }

  int create_window(const WindowSpec& spec) override {
    SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (spec.opengl) flags |= SDL_WINDOW_OPENGL;
    if (spec.resizable) flags |= SDL_WINDOW_RESIZABLE;
    if (spec.borderless) flags |= SDL_WINDOW_BORDERLESS;
    SDL_Window* window = SDL_CreateWindow(spec.title.c_str(), spec.width, spec.height, flags);
    if (window == nullptr && spec.opengl) {
      window = SDL_CreateWindow(spec.title.c_str(), spec.width, spec.height, flags & ~SDL_WINDOW_OPENGL);
    }
    if (window == nullptr) {
      std::fprintf(stderr, "[nightcap] SDL_CreateWindow failed: %s\n", SDL_GetError());
      return 0;
    }
    SDL_SetWindowPosition(window, spec.x, spec.y);
    return static_cast<int>(SDL_GetWindowID(window));
  }
  void destroy_window(int window) override {
    if (SDL_Window* w = find(window)) SDL_DestroyWindow(w);
  }
  void set_title(int window, const std::string& title) override {
    if (SDL_Window* w = find(window)) SDL_SetWindowTitle(w, title.c_str());
  }
  void set_frame(int window, int x, int y, int width, int height) override {
    SDL_Window* w = find(window);
    if (w == nullptr) return;
    SDL_SetWindowSize(w, width, height);
    SDL_SetWindowPosition(w, x, y);
  }
  void get_frame(int window, int& x, int& y, int& width, int& height) override {
    x = y = width = height = 0;
    if (SDL_Window* w = find(window)) {
      SDL_GetWindowPosition(w, &x, &y);
      SDL_GetWindowSize(w, &width, &height);
    }
  }
  void show(int window, bool visible) override {
    SDL_Window* w = find(window);
    if (w == nullptr) return;
    if (visible) {
      SDL_ShowWindow(w);
    } else {
      SDL_HideWindow(w);
    }
  }
  void raise(int window) override {
    if (SDL_Window* w = find(window)) SDL_RaiseWindow(w);
  }
  void minimize(int window) override {
    if (SDL_Window* w = find(window)) SDL_MinimizeWindow(w);
  }
  void restore(int window) override {
    if (SDL_Window* w = find(window)) SDL_RestoreWindow(w);
  }
  void set_fullscreen(int window, bool fullscreen) override {
    if (SDL_Window* w = find(window)) SDL_SetWindowFullscreen(w, fullscreen);
  }
  double window_scale(int window) override {
    SDL_Window* w = find(window);
    return w != nullptr ? static_cast<double>(SDL_GetWindowPixelDensity(w)) : 1.0;
  }

  std::vector<Display> displays() override {
    std::vector<Display> out;
    int count = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    for (int i = 0; ids != nullptr && i < count; ++i) {
      SDL_Rect bounds{};
      SDL_GetDisplayBounds(ids[i], &bounds);
      Display d;
      d.x = bounds.x, d.y = bounds.y, d.width = bounds.w, d.height = bounds.h;
      d.scale = static_cast<double>(SDL_GetDisplayContentScale(ids[i]));
      if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(ids[i]); mode != nullptr && mode->refresh_rate > 0) {
        d.refresh_hz = static_cast<double>(mode->refresh_rate);
      }
      if (const char* name = SDL_GetDisplayName(ids[i])) d.name = name;
      out.push_back(d);
    }
    SDL_free(ids);
    if (out.empty()) out.push_back(Display{0, 0, 1920, 1080, 1, 60, ""});
    return out;
  }
  void mouse_position(double& x, double& y) override {
    float fx = 0, fy = 0;
    SDL_GetGlobalMouseState(&fx, &fy);
    x = static_cast<double>(fx);
    y = static_cast<double>(fy);
  }

  void poll(int timeout_ms, std::vector<RawEvent>& out) override {
    SDL_Event event;
    bool got = timeout_ms > 0 ? SDL_WaitEventTimeout(&event, timeout_ms) : SDL_PollEvent(&event);
    while (got) {
      translate(event, out);
      got = SDL_PollEvent(&event);
    }
    gc::flush();
  }
  void wake() override {
    SDL_Event event{};
    event.type = SDL_EVENT_USER;
    SDL_PushEvent(&event);
  }

  std::string clipboard() override {
    char* text = SDL_GetClipboardText();
    std::string out = text != nullptr ? text : "";
    SDL_free(text);
    return out;
  }
  void set_clipboard(const std::string& text) override { SDL_SetClipboardText(text.c_str()); }
  void set_cursor_visible(bool visible) override {
    if (visible) {
      SDL_ShowCursor();
    } else {
      SDL_HideCursor();
    }
  }

  SDL_Cursor* custom_cursor(const unsigned char* rgba, int width, int height, int hot_x, int hot_y) {
    std::string key(reinterpret_cast<const char*>(rgba), static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    key.append(reinterpret_cast<const char*>(&width), sizeof width).append(reinterpret_cast<const char*>(&hot_x), sizeof hot_x);
    key.append(reinterpret_cast<const char*>(&hot_y), sizeof hot_y);
    if (const auto found = custom_cursors_.find(key); found != custom_cursors_.end()) return found->second;
    SDL_Surface* surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, const_cast<unsigned char*>(rgba), width * 4);
    if (surface == nullptr) return nullptr;
    SDL_Cursor* created = SDL_CreateColorCursor(surface, hot_x, hot_y);
    SDL_DestroySurface(surface);
    if (created == nullptr) return nullptr;
    // A cursor the client animates swaps pictures every few frames.
    constexpr std::size_t kMaxCustomCursors = 16;
    if (custom_cursors_.size() >= kMaxCustomCursors) {
      const auto oldest = std::find_if(custom_cursors_.begin(), custom_cursors_.end(),
                                       [this](const auto& entry) { return entry.second != current_cursor_; });
      if (oldest != custom_cursors_.end()) {
        SDL_DestroyCursor(oldest->second);
        custom_cursors_.erase(oldest);
      }
    }
    custom_cursors_.emplace(std::move(key), created);
    return created;
  }

  SDL_Cursor* system_cursor(int shape) {
    const std::size_t index = static_cast<std::size_t>(shape < 0 || shape > 2 ? 0 : shape);
    if (system_cursors_[index] == nullptr) {
      const SDL_SystemCursor id = index == 1 ? SDL_SYSTEM_CURSOR_TEXT : index == 2 ? SDL_SYSTEM_CURSOR_POINTER : SDL_SYSTEM_CURSOR_DEFAULT;
      system_cursors_[index] = SDL_CreateSystemCursor(id);
    }
    return system_cursors_[index];
  }

  void set_cursor(int shape, const unsigned char* rgba, int width, int height, int hot_x, int hot_y) override {
    SDL_Cursor* wanted = nullptr;
    if (shape == 3 && rgba != nullptr && width > 0 && height > 0) wanted = custom_cursor(rgba, width, height, hot_x, hot_y);
    if (wanted == nullptr) wanted = system_cursor(shape == 3 ? 0 : shape);
    // A desktop without the shape keeps the cursor SDL already shows.
    if (wanted != nullptr && wanted != current_cursor_ && SDL_SetCursor(wanted)) current_cursor_ = wanted;
  }

  int create_gl_context(int window, int major, int minor) override {
    SDL_Window* w = find(window);
    if (w == nullptr) return 0;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GLContext context = SDL_GL_CreateContext(w);
    if (context == nullptr) {
      std::fprintf(stderr, "[nightcap] SDL_GL_CreateContext failed: %s\n", SDL_GetError());
      return 0;
    }
    contexts_.push_back(context);
    return static_cast<int>(contexts_.size());
  }
  void destroy_gl_context(int context) override {
    if (context <= 0 || static_cast<std::size_t>(context) > contexts_.size() || contexts_[static_cast<std::size_t>(context) - 1] == nullptr) return;
    SDL_GL_DestroyContext(contexts_[static_cast<std::size_t>(context) - 1]);
    contexts_[static_cast<std::size_t>(context) - 1] = nullptr;
  }
  void make_current(int context, int window) override {
    SDL_Window* w = find(window);
    if (context <= 0 || static_cast<std::size_t>(context) > contexts_.size()) {
      SDL_GL_MakeCurrent(nullptr, nullptr);
      return;
    }
    SDL_GL_MakeCurrent(w, contexts_[static_cast<std::size_t>(context) - 1]);
  }
  void swap(int window) override {
    if (SDL_Window* w = find(window)) SDL_GL_SwapWindow(w);
  }
  void set_swap_interval(int interval) override { SDL_GL_SetSwapInterval(interval); }
  void* gl_proc(const char* name) override { return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name)); }

 private:
  static SDL_Window* find(int id) { return id > 0 ? SDL_GetWindowFromID(static_cast<SDL_WindowID>(id)) : nullptr; }

  void translate(const SDL_Event& e, std::vector<RawEvent>& out) {
    RawEvent r;
    switch (e.type) {
      case SDL_EVENT_QUIT: r.kind = EventKind::kQuit; break;
      case SDL_EVENT_WINDOW_RESIZED:
        r.kind = EventKind::kWindowResized;
        r.window = static_cast<int>(e.window.windowID);
        r.dx = e.window.data1, r.dy = e.window.data2;
        break;
      case SDL_EVENT_WINDOW_MOVED:
        r.kind = EventKind::kWindowMoved;
        r.window = static_cast<int>(e.window.windowID);
        r.x = e.window.data1, r.y = e.window.data2;
        break;
      case SDL_EVENT_WINDOW_FOCUS_GAINED: r.kind = EventKind::kWindowFocus; r.window = static_cast<int>(e.window.windowID); break;
      case SDL_EVENT_WINDOW_FOCUS_LOST: r.kind = EventKind::kWindowBlur; r.window = static_cast<int>(e.window.windowID); break;
      case SDL_EVENT_WINDOW_CLOSE_REQUESTED: r.kind = EventKind::kWindowClose; r.window = static_cast<int>(e.window.windowID); break;
      case SDL_EVENT_WINDOW_MINIMIZED: r.kind = EventKind::kWindowMinimized; r.window = static_cast<int>(e.window.windowID); break;
      case SDL_EVENT_WINDOW_RESTORED: r.kind = EventKind::kWindowRestored; r.window = static_cast<int>(e.window.windowID); break;
      case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: r.kind = EventKind::kWindowFullscreen; r.window = static_cast<int>(e.window.windowID); break;
      case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: r.kind = EventKind::kWindowWindowed; r.window = static_cast<int>(e.window.windowID); break;
      case SDL_EVENT_MOUSE_MOTION:
        r.kind = (e.motion.state & SDL_BUTTON_LMASK) != 0 ? EventKind::kMouseDragged : EventKind::kMouseMoved;
        r.window = static_cast<int>(e.motion.windowID);
        r.x = static_cast<double>(e.motion.x), r.y = static_cast<double>(e.motion.y);
        r.dx = static_cast<double>(e.motion.xrel), r.dy = static_cast<double>(e.motion.yrel);
        r.modifiers = mac_modifiers(SDL_GetModState());
        break;
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
      case SDL_EVENT_MOUSE_BUTTON_UP:
        r.kind = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? EventKind::kMouseDown : EventKind::kMouseUp;
        r.window = static_cast<int>(e.button.windowID);
        r.x = static_cast<double>(e.button.x), r.y = static_cast<double>(e.button.y);
        r.button = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : 2;
        r.click_count = e.button.clicks;
        r.modifiers = mac_modifiers(SDL_GetModState());
        break;
      case SDL_EVENT_MOUSE_WHEEL:
        r.kind = EventKind::kScroll;
        r.window = static_cast<int>(e.wheel.windowID);
        r.x = static_cast<double>(e.wheel.mouse_x), r.y = static_cast<double>(e.wheel.mouse_y);
        r.dx = static_cast<double>(e.wheel.x) * 10, r.dy = static_cast<double>(e.wheel.y) * 10;
        r.modifiers = mac_modifiers(SDL_GetModState());
        break;
      case SDL_EVENT_KEY_DOWN:
      case SDL_EVENT_KEY_UP: {
        r.window = static_cast<int>(e.key.windowID);
        r.key = mac_key(e.key.scancode);
        r.modifiers = mac_modifiers(e.key.mod);
        r.repeat = e.key.repeat;
        if (is_modifier_key(e.key.scancode)) {
          r.kind = EventKind::kFlagsChanged;
        } else {
          r.kind = e.type == SDL_EVENT_KEY_DOWN ? EventKind::kKeyDown : EventKind::kKeyUp;
          r.text = utf8_of(SDL_GetKeyFromScancode(e.key.scancode, e.key.mod, true));
        }
        break;
      }
      case SDL_EVENT_GAMEPAD_ADDED:
      case SDL_EVENT_GAMEPAD_REMAPPED:
      case SDL_EVENT_GAMEPAD_REMOVED:
        pad_.handle_event({e.common.timestamp, platform::GamepadConnectionEvent{e.gdevice.which, e.type != SDL_EVENT_GAMEPAD_REMOVED, {},
                                                                                 e.type == SDL_EVENT_GAMEPAD_REMAPPED}});
        return;
      case SDL_EVENT_AUDIO_DEVICE_ADDED:
      case SDL_EVENT_AUDIO_DEVICE_REMOVED:
      case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED:
        audio_devices_changed();
        return;
      case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        pad_.handle_event({e.common.timestamp, platform::GamepadAxisEvent{e.gaxis.which, e.gaxis.axis, e.gaxis.value}});
        return;
      case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
      case SDL_EVENT_GAMEPAD_BUTTON_UP:
        pad_.handle_event({e.common.timestamp, platform::GamepadButtonEvent{e.gbutton.which, e.gbutton.button, e.gbutton.down}});
        return;
      default: return;
    }
    out.push_back(std::move(r));
  }

  std::vector<SDL_GLContext> contexts_;
  platform::SdlGamepadManager pad_;
  std::map<std::string, SDL_Cursor*> custom_cursors_;
  SDL_Cursor* system_cursors_[3] = {};
  SDL_Cursor* current_cursor_ = nullptr;
};

}  // namespace

std::unique_ptr<Backend> make_sdl_backend() {
  auto backend = std::make_unique<SdlBackend>();
  if (!backend->init()) return nullptr;
  return backend;
}

}  // namespace nightcap::darwin::appkit

#else

namespace nightcap::darwin::appkit {
std::unique_ptr<Backend> make_sdl_backend() { return nullptr; }
}  // namespace nightcap::darwin::appkit

#endif
