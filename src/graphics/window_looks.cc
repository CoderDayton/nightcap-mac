// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/window_looks.h"

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>
#include <sys/mman.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <string_view>
#include <system_error>

#include "wayland_client.h"
#include "x11_client.h"

namespace nightcap::graphics {
namespace {

using wl::Interface;
using wl::Message;
using wl::Proxy;

const Interface* g_no_types[1] = {nullptr};
const Interface* g_palette_types[2];
const Interface* g_shadow_types[2];
const Interface* g_surface_type[1];
const Interface* g_buffer_type[1];

const Message kPaletteRequests[] = {{"set_palette", "s", g_no_types}, {"release", "", nullptr}};
const Interface kPalette{"org_kde_kwin_server_decoration_palette", 1, 2, kPaletteRequests, 0, nullptr};
const Message kPaletteManagerRequests[] = {{"create", "no", g_palette_types}};
const Interface kPaletteManager{
    "org_kde_kwin_server_decoration_palette_manager", 1, 1, kPaletteManagerRequests, 0, nullptr};

const Message kShadowRequests[] = {
    {"commit", "", nullptr},
    {"attach_left", "o", g_buffer_type},
    {"attach_top_left", "o", g_buffer_type},
    {"attach_top", "o", g_buffer_type},
    {"attach_top_right", "o", g_buffer_type},
    {"attach_right", "o", g_buffer_type},
    {"attach_bottom_right", "o", g_buffer_type},
    {"attach_bottom", "o", g_buffer_type},
    {"attach_bottom_left", "o", g_buffer_type},
    {"set_left_offset", "f", g_no_types},
    {"set_top_offset", "f", g_no_types},
    {"set_right_offset", "f", g_no_types},
    {"set_bottom_offset", "f", g_no_types},
    {"destroy", "2", nullptr}};
const Interface kShadow{"org_kde_kwin_shadow", 2, 14, kShadowRequests, 0, nullptr};
const Message kShadowManagerRequests[] = {
    {"create", "no", g_shadow_types}, {"unset", "o", g_surface_type}, {"destroy", "2", nullptr}};
const Interface kShadowManager{"org_kde_kwin_shadow_manager", 2, 3, kShadowManagerRequests, 0, nullptr};

// The shadow of a sheet a little above the desktop, lit from above. Offsets are how far it reaches past each edge.
constexpr double kBlur = 7, kDrop = 4, kStrength = 0.35;
constexpr int kSide = 18, kAbove = 14, kBelow = 22;
// How far a corner tile reaches in under the window, until the shadow is even along the edge.
constexpr int kInside = 24;

struct Tile {
    int width, height;
    // Of its top-left pixel, from the window's nearest left or right and top or bottom edge, inwards positive. Far
    // from an edge the shadow is even.
    double left, top;
    bool from_right, from_bottom;
};
constexpr double kFar = 1000;
// In the order of the attach requests.
constexpr std::array<Tile, 8> kTiles{{
    {kSide, 1, -kSide, kFar, false, false},
    {kSide + kInside, kAbove + kInside, -kSide, -kAbove, false, false},
    {1, kAbove, kFar, -kAbove, false, false},
    {kSide + kInside, kAbove + kInside, -kSide, -kAbove, true, false},
    {kSide, 1, -kSide, kFar, true, false},
    {kSide + kInside, kBelow + kInside, -kSide, -kBelow, true, true},
    {1, kBelow, kFar, -kBelow, false, true},
    {kSide + kInside, kBelow + kInside, -kSide, -kBelow, false, true},
}};

double Covered(double inside) { return 0.5 * std::erfc(-inside / (kBlur * std::numbers::sqrt2)); }

void Draw(const Tile& tile, std::uint32_t* pixels) {
    for (int y = 0; y < tile.height; ++y) {
        const int down = tile.from_bottom ? tile.height - 1 - y : y;
        const double inside_y = tile.top + down + 0.5 + (tile.from_bottom ? kDrop : -kDrop);
        for (int x = 0; x < tile.width; ++x) {
            const int across = tile.from_right ? tile.width - 1 - x : x;
            const double alpha = kStrength * Covered(tile.left + across + 0.5) * Covered(inside_y);
            pixels[y * tile.width + x] = static_cast<std::uint32_t>(std::lround(alpha * 255)) << 24;
        }
    }
}

struct Look {
    Proxy* palette = nullptr;
    std::uint32_t color = 0;
    Proxy* shadow = nullptr;
};

struct Looks {
    const wl::Wayland& w;
    Proxy* display = nullptr;
    wl::Queue* queue = nullptr;
    Proxy* wrapper = nullptr;
    Proxy* registry = nullptr;
    Proxy* palettes = nullptr;
    Proxy* shadows = nullptr;
    Proxy* shm = nullptr;
    std::array<Proxy*, kTiles.size()> tiles{};
    std::map<SDL_WindowID, Look> windows;

    explicit Looks(const wl::Wayland& wayland) : w(wayland) {}

    ~Looks() {
        for (auto& [id, look] : windows) Drop(look);
        for (Proxy* tile : tiles) {
            if (tile != nullptr) w.Destroy(tile, 0);
        }
        if (shadows != nullptr) w.Destroy(shadows, w.version(shadows) >= 2 ? 2 : -1);
        for (Proxy* global : {palettes, shm, registry}) {
            if (global != nullptr) w.Destroy(global, -1);
        }
        if (wrapper != nullptr) w.destroy_wrapper(wrapper);
        if (queue != nullptr) w.destroy_queue(queue);
        w.flush(display);
    }

    void DropShadow(Look& look) const {
        if (look.shadow != nullptr) w.Destroy(look.shadow, w.version(look.shadow) >= 2 ? 13 : -1);
        look.shadow = nullptr;
    }
    void DropPalette(Look& look) const {
        if (look.palette != nullptr) w.Destroy(look.palette, 1);
        look.palette = nullptr;
    }
    void Drop(Look& look) const {
        DropPalette(look);
        DropShadow(look);
    }

    static void Global(void* data, Proxy* registry, std::uint32_t name, const char* interface, std::uint32_t version) {
        auto* self = static_cast<Looks*>(data);
        const auto bind = [&](const Interface* kind, std::uint32_t most) {
            const std::uint32_t use = std::min(version, most);
            return self->w.marshal(registry, 0, kind, use, 0, name, kind->name, use, nullptr);
        };
        const std::string_view is(interface);
        if (is == kPaletteManager.name && self->palettes == nullptr) self->palettes = bind(&kPaletteManager, 1);
        if (is == kShadowManager.name && self->shadows == nullptr) self->shadows = bind(&kShadowManager, 2);
        if (is == "wl_shm" && self->shm == nullptr) self->shm = bind(self->w.shm, 1);
    }
    static void GlobalRemove(void*, Proxy*, std::uint32_t) {}

    bool MakeTiles() {
        if (tiles.front() != nullptr) return true;
        std::size_t size = 0;
        for (const Tile& tile : kTiles) size += static_cast<std::size_t>(tile.width * tile.height) * 4;
        const wl::Pool shared = w.OpenPool(shm, size);
        if (shared.pool == nullptr) return false;
        std::size_t at = 0;
        for (std::size_t i = 0; i < kTiles.size(); ++i) {
            const Tile& tile = kTiles[i];
            Draw(tile, reinterpret_cast<std::uint32_t*>(shared.pixels + at));
            tiles[i] = w.MakeBuffer(shared.pool, at, tile.width, tile.height, wl::kArgb8888);
            at += static_cast<std::size_t>(tile.width * tile.height) * 4;
        }
        w.Destroy(shared.pool, 1);
        munmap(shared.pixels, size);
        return true;
    }
};

std::unique_ptr<Looks> g_looks;
bool g_unavailable = false;

Proxy* WindowPointer(SDL_Window* window, const char* property) {
    return static_cast<Proxy*>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), property, nullptr));
}

std::unique_ptr<Looks> Open(SDL_Window* window) {
    const char* driver = SDL_GetCurrentVideoDriver();
    if (driver == nullptr || std::string_view(driver) != "wayland") return nullptr;
    const wl::Wayland* w = wl::Load();
    Proxy* display = WindowPointer(window, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER);
    if (w == nullptr || display == nullptr) return nullptr;
    g_palette_types[0] = &kPalette;
    g_shadow_types[0] = &kShadow;
    g_palette_types[1] = g_shadow_types[1] = g_surface_type[0] = w->surface;
    g_buffer_type[0] = w->buffer;

    auto looks = std::make_unique<Looks>(*w);
    looks->display = display;
    looks->queue = w->create_queue(display);
    looks->wrapper = w->create_wrapper(display);
    if (looks->queue == nullptr || looks->wrapper == nullptr) return nullptr;
    w->set_queue(looks->wrapper, looks->queue);
    looks->registry = w->marshal(looks->wrapper, 1, w->registry, w->version(looks->wrapper), 0, nullptr);
    static void (*listener[])(void) = {
        reinterpret_cast<void (*)(void)>(&Looks::Global), reinterpret_cast<void (*)(void)>(&Looks::GlobalRemove)};
    if (looks->registry == nullptr || w->add_listener(looks->registry, listener, looks.get()) != 0) return nullptr;
    if (w->roundtrip_queue(display, looks->queue) < 0) return nullptr;
    if (looks->palettes == nullptr && looks->shadows == nullptr) return nullptr;
    return looks;
}

Looks* For(SDL_Window* window) {
    if (window == nullptr || g_unavailable) return nullptr;
    if (g_looks == nullptr) {
        g_looks = Open(window);
        g_unavailable = g_looks == nullptr;
    }
    return g_looks.get();
}

struct Rgb {
    int r, g, b;
};
Rgb Split(std::uint32_t rgb) {
    return {static_cast<int>(rgb >> 16 & 0xff), static_cast<int>(rgb >> 8 & 0xff), static_cast<int>(rgb & 0xff)};
}
std::string Text(const Rgb& c) { return std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b); }

// KWin watches the files it has read, so it must never see one half written or touched without a change.
bool Keep(const std::filesystem::path& file, const std::string& text) {
    std::ifstream had(file);
    if (had && std::string(std::istreambuf_iterator<char>(had), {}) == text) return true;
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::filesystem::path fresh = file;
    fresh += ".new";
    std::ofstream out(fresh, std::ios::trunc);
    out << text;
    out.close();
    if (!out) return false;
    std::filesystem::rename(fresh, file, error);
    return !error;
}

std::filesystem::path KeepScheme(std::uint32_t rgb, const std::filesystem::path& folder) {
    std::array<char, 24> name{};
    std::snprintf(name.data(), name.size(), "title-%06x.colors", static_cast<unsigned>(rgb & 0xffffff));
    std::filesystem::path file = folder / name.data();
    return Keep(file, TitleBarScheme(rgb)) ? file : std::filesystem::path{};
}

// KWin reads the scheme's path from the window. It reads nothing else here: other desktops keep their own title bar.
void SetX11TitleBar(const x11::Xlib& x, SDL_Window* window, const std::filesystem::path& file) {
    constexpr x11::Id kString = 31;
    void* const display = x11::DisplayOf(window);
    const x11::Id own = x11::WindowOf(window);
    if (display == nullptr || own == 0) return;
    const x11::Id scheme = x.atom(display, "_KDE_NET_WM_COLOR_SCHEME", 0);
    if (file.empty()) {
        x.delete_property(display, own, scheme);
    } else {
        const std::string& path = file.native();
        x.set_property(display, own, scheme, kString, 8, 0, reinterpret_cast<const unsigned char*>(path.data()),
                       static_cast<int>(path.size()));
    }
    x.flush(display);
}

}  // namespace

std::string TitleBarScheme(std::uint32_t rgb) {
    const Rgb bar = Split(rgb);
    const bool light = bar.r * 299 + bar.g * 587 + bar.b * 114 > 140 * 1000;
    const Rgb ink = light ? Rgb{35, 38, 41} : Rgb{252, 252, 252};
    const auto faded = [](int over, int under) { return (over * 3 + under * 2) / 5; };
    const Rgb faint{faded(ink.r, bar.r), faded(ink.g, bar.g), faded(ink.b, bar.b)};
    std::string scheme = "[General]\nColorScheme=Nightcap\nName=Nightcap\n\n[WM]\n";
    for (const char* key : {"activeBackground", "inactiveBackground", "frame", "inactiveFrame"}) {
        scheme += std::string(key) + "=" + Text(bar) + "\n";
    }
    scheme += "activeForeground=" + Text(ink) + "\ninactiveForeground=" + Text(faint) + "\n";
    // The title bar's own menu.
    for (const char* set : {"Window", "View", "Button"}) {
        scheme += std::string("\n[Colors:") + set + "]\nBackgroundNormal=" + Text(bar) +
                  "\nBackgroundAlternate=" + Text(bar) + "\nForegroundNormal=" + Text(ink) +
                  "\nForegroundInactive=" + Text(faint) + "\n";
    }
    return scheme;
}

void SetTitleBarColor(SDL_Window* window, std::optional<std::uint32_t> color, const std::filesystem::path& folder) {
    if (const x11::Xlib* const x = x11::Load(); x != nullptr && window != nullptr) {
        const std::filesystem::path file = color && folder.is_absolute() ? KeepScheme(*color, folder) : "";
        return SetX11TitleBar(*x, window, file);
    }
    if (!color) {
        if (g_looks == nullptr || window == nullptr) return;
        const auto look = g_looks->windows.find(SDL_GetWindowID(window));
        if (look == g_looks->windows.end() || look->second.palette == nullptr) return;
        g_looks->DropPalette(look->second);
        g_looks->w.flush(g_looks->display);
        return;
    }
    const std::uint32_t rgb = *color;
    Looks* const looks = For(window);
    if (looks == nullptr || looks->palettes == nullptr || !folder.is_absolute()) return;
    Look& look = looks->windows[SDL_GetWindowID(window)];
    if (look.palette != nullptr && look.color == rgb) return;
    Proxy* surface = WindowPointer(window, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER);
    if (surface == nullptr) return;

    const std::filesystem::path file = KeepScheme(rgb, folder);
    if (file.empty()) return;

    const wl::Wayland& w = looks->w;
    if (look.palette == nullptr) look.palette = w.marshal(looks->palettes, 0, &kPalette, 1, 0, nullptr, surface);
    if (look.palette == nullptr) return;
    w.marshal(look.palette, 0, nullptr, 1, 0, file.c_str());
    look.color = rgb;
    w.flush(looks->display);
}

void SetWindowShadow(SDL_Window* window, bool on) {
    Looks* const looks = For(window);
    if (looks == nullptr || looks->shadows == nullptr || looks->shm == nullptr) return;
    Look& look = looks->windows[SDL_GetWindowID(window)];
    if ((look.shadow != nullptr) == on) return;
    Proxy* surface = WindowPointer(window, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER);
    if (surface == nullptr) return;
    const wl::Wayland& w = looks->w;
    const std::uint32_t version = w.version(looks->shadows);
    if (!on) {
        w.marshal(looks->shadows, 1, nullptr, version, 0, surface);
        looks->DropShadow(look);
        return;
    }
    if (!looks->MakeTiles()) return;
    look.shadow = w.marshal(looks->shadows, 0, &kShadow, version, 0, nullptr, surface);
    if (look.shadow == nullptr) return;
    for (std::size_t i = 0; i < kTiles.size(); ++i) {
        w.marshal(look.shadow, static_cast<std::uint32_t>(1 + i), nullptr, version, 0, looks->tiles[i]);
    }
    constexpr std::array kOffsets{kSide, kAbove, kSide, kBelow};
    for (std::size_t i = 0; i < kOffsets.size(); ++i) {
        // 24.8 fixed point.
        w.marshal(look.shadow, static_cast<std::uint32_t>(9 + i), nullptr, version, 0, kOffsets[i] * 256);
    }
    w.marshal(look.shadow, 0, nullptr, version, 0);
    w.dispatch_queue_pending(looks->display, looks->queue);
}

void ForgetWindowLooks(SDL_Window* window) {
    if (g_looks == nullptr || window == nullptr) return;
    const auto look = g_looks->windows.find(SDL_GetWindowID(window));
    if (look == g_looks->windows.end()) return;
    g_looks->Drop(look->second);
    g_looks->windows.erase(look);
}

void CloseWindowLooks() {
    g_looks.reset();
    g_unavailable = false;
}

}  // namespace nightcap::graphics
