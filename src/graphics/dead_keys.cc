// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/dead_keys.h"

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <string>

#include "wayland_client.h"
#include "x11_client.h"

namespace nightcap::graphics {
namespace {

using wl::Proxy;

// libxkbcommon's stable ABI, loaded at run time as SDL does.
struct Xkb {
    void* (*context_new)(int flags);
    void (*context_unref)(void*);
    void* (*keymap_new)(void* context, const char* text, std::size_t length, int format, int flags);
    void (*keymap_unref)(void*);
    std::uint32_t (*mod_index)(void* keymap, const char* name);
    void* (*state_new)(void* keymap);
    void (*state_unref)(void*);
    int (*update_mask)(void* state, std::uint32_t depressed, std::uint32_t latched, std::uint32_t locked,
                       std::uint32_t depressed_group, std::uint32_t latched_group, std::uint32_t locked_group);
    std::uint32_t (*one_symbol)(void* state, std::uint32_t code);
};

const Xkb* LoadXkb() {
    static const Xkb* const loaded = []() -> const Xkb* {
        void* library = dlopen("libxkbcommon.so.0", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) return nullptr;
        static Xkb x{};
        const auto load = [&]<typename T>(const char* name, T& out) {
            out = reinterpret_cast<T>(dlsym(library, name));
            return out != nullptr;
        };
        const bool all = load("xkb_context_new", x.context_new) && load("xkb_context_unref", x.context_unref) &&
                         load("xkb_keymap_new_from_buffer", x.keymap_new) && load("xkb_keymap_unref", x.keymap_unref) &&
                         load("xkb_keymap_mod_get_index", x.mod_index) && load("xkb_state_new", x.state_new) &&
                         load("xkb_state_unref", x.state_unref) && load("xkb_state_update_mask", x.update_mask) &&
                         load("xkb_state_key_get_one_sym", x.one_symbol);
        return all ? &x : nullptr;
    }();
    return loaded;
}

// The dead_* symbols of xkbcommon-keysyms.h and Multi_key; accessibility keys sit between the two runs.
bool Dead(std::uint32_t symbol) {
    return symbol == 0xff20 || (symbol >= 0xfe50 && symbol <= 0xfe6f) || (symbol >= 0xfe80 && symbol <= 0xfe93);
}

// A keyboard of our own, bound only long enough to be told the keymap and the group in use.
struct Keyboard {
    const wl::Wayland& w;
    Proxy* display;
    wl::Queue* queue = nullptr;
    Proxy* wrapper = nullptr;
    Proxy* registry = nullptr;
    Proxy* seat = nullptr;
    Proxy* keyboard = nullptr;
    bool has_keys = false;
    std::uint32_t group = 0;
    std::string keymap;

    Keyboard(const wl::Wayland& wayland, Proxy* connection) : w(wayland), display(connection) {}
    Keyboard(const Keyboard&) = delete;
    Keyboard& operator=(const Keyboard&) = delete;
    ~Keyboard() {
        if (keyboard != nullptr) w.Destroy(keyboard, w.version(keyboard) >= 3 ? 0 : -1);
        if (seat != nullptr) w.Destroy(seat, w.version(seat) >= 5 ? 3 : -1);
        if (registry != nullptr) w.Destroy(registry, -1);
        if (wrapper != nullptr) w.destroy_wrapper(wrapper);
        if (queue != nullptr) w.destroy_queue(queue);
        w.flush(display);
    }

    void Read() {
        queue = w.create_queue(display);
        wrapper = w.create_wrapper(display);
        if (queue == nullptr || wrapper == nullptr) return;
        w.set_queue(wrapper, queue);
        registry = w.marshal(wrapper, 1, w.registry, w.version(wrapper), 0, nullptr);
        static void (*globals[])(void) = {
            reinterpret_cast<void (*)(void)>(&Global), reinterpret_cast<void (*)(void)>(&GlobalRemove)};
        static void (*seats[])(void) = {
            reinterpret_cast<void (*)(void)>(&Capabilities), reinterpret_cast<void (*)(void)>(&Name)};
        static void (*keys[])(void) = {
            reinterpret_cast<void (*)(void)>(&Keymap), reinterpret_cast<void (*)(void)>(&Enter),
            reinterpret_cast<void (*)(void)>(&Leave),  reinterpret_cast<void (*)(void)>(&Key),
            reinterpret_cast<void (*)(void)>(&Held),   reinterpret_cast<void (*)(void)>(&Repeat)};
        if (!Listen(registry, globals) || !Listen(seat, seats) || !has_keys) return;
        keyboard = w.marshal(seat, 1, w.keyboard, w.version(seat), 0, nullptr);
        Listen(keyboard, keys);
    }

    bool Listen(Proxy* proxy, void (**listener)(void)) {
        return proxy != nullptr && w.add_listener(proxy, listener, this) == 0 && w.roundtrip_queue(display, queue) >= 0;
    }

    static void Global(void* data, Proxy* registry, std::uint32_t name, const char* interface, std::uint32_t version) {
        auto* self = static_cast<Keyboard*>(data);
        if (self->seat != nullptr || std::strcmp(interface, "wl_seat") != 0) return;
        const std::uint32_t use = std::min(version, 5U);
        self->seat = self->w.marshal(registry, 0, self->w.seat, use, 0, name, interface, use, nullptr);
    }
    static void GlobalRemove(void*, Proxy*, std::uint32_t) {}
    static void Capabilities(void* data, Proxy*, std::uint32_t kinds) {
        static_cast<Keyboard*>(data)->has_keys = (kinds & 2) != 0;
    }
    static void Name(void*, Proxy*, const char*) {}
    static void Keymap(void* data, Proxy*, std::uint32_t format, std::int32_t fd, std::uint32_t size) {
        if (format == 1 && size != 0) {
            void* const text = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
            if (text != MAP_FAILED) {
                const auto* const begin = static_cast<const char*>(text);
                static_cast<Keyboard*>(data)->keymap.assign(begin, strnlen(begin, size));
                munmap(text, size);
            }
        }
        close(fd);
    }
    static void Enter(void*, Proxy*, std::uint32_t, Proxy*, void*) {}
    static void Leave(void*, Proxy*, std::uint32_t, Proxy*) {}
    static void Key(void*, Proxy*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) {}
    static void Held(void* data, Proxy*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                     std::uint32_t group) {
        static_cast<Keyboard*>(data)->group = group;
    }
    static void Repeat(void*, Proxy*, std::int32_t, std::int32_t) {}
};

DeadKeys DeadKeysOf(const x11::Xlib& x, void* display) {
    constexpr unsigned kCoreKeyboard = 0x100;
    DeadKeys found;
    x11::KeyboardState state{};
    if (display == nullptr || x.keyboard_state(display, kCoreKeyboard, &state) != 0) return found;
    // An X11 key code is the Linux one plus 8.
    for (std::uint32_t key = 1; key < 248; ++key) {
        for (int level = 0; level < 4; ++level) {
            const auto symbol = static_cast<std::uint32_t>(
                x.key_symbol(display, static_cast<unsigned char>(key + 8), state.group, level));
            if (Dead(symbol)) found[key][static_cast<std::size_t>(level)] = symbol;
        }
    }
    return found;
}

}  // namespace

DeadKeys DeadKeysIn(std::string_view keymap, std::uint32_t group) {
    DeadKeys found;
    const Xkb* const x = LoadXkb();
    if (x == nullptr || keymap.empty()) return found;
    // The text names nothing outside itself, so the context needs no include folders.
    void* const context = x->context_new(1);
    if (context == nullptr) return found;
    if (void* const map = x->keymap_new(context, keymap.data(), keymap.size(), 1, 0)) {
        if (void* const state = x->state_new(map)) {
            const auto mask = [&](const char* name) {
                const std::uint32_t index = x->mod_index(map, name);
                return index < 32 ? 1U << index : 0U;
            };
            const std::uint32_t shift = mask("Shift"), alt_gr = mask("Mod5");
            const std::array held{0U, shift, alt_gr, shift | alt_gr};
            for (std::size_t level = 0; level < held.size(); ++level) {
                x->update_mask(state, held[level], 0, 0, 0, 0, group);
                // An xkb key code is the Linux one plus 8.
                for (std::uint32_t key = 1; key < 248; ++key) {
                    if (const std::uint32_t symbol = x->one_symbol(state, key + 8); Dead(symbol))
                        found[key][level] = symbol;
                }
            }
            x->state_unref(state);
        }
        x->keymap_unref(map);
    }
    x->context_unref(context);
    return found;
}

DeadKeys FindDeadKeys(SDL_Window* window) {
    if (const x11::Xlib* const x = x11::Load(); x != nullptr && window != nullptr) {
        return DeadKeysOf(*x, x11::DisplayOf(window));
    }
    const char* const driver = SDL_GetCurrentVideoDriver();
    if (window == nullptr || driver == nullptr || std::strcmp(driver, "wayland") != 0) return {};
    const wl::Wayland* const w = wl::Load();
    auto* const display = static_cast<Proxy*>(
        SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
    if (w == nullptr || display == nullptr) return {};
    Keyboard keyboard(*w, display);
    keyboard.Read();
    return DeadKeysIn(keyboard.keymap, keyboard.group);
}

}  // namespace nightcap::graphics
