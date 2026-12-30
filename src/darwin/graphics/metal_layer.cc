// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CAMetalLayer's drawables: the swapchain of the window whose view the layer
// is set on.

#include "metal_layer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

#include "appkit/ak.h"
#include "libsystem/clock.h"
#include "metal.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/graphics/view_surfaces.h"
#include "nightcap/graphics/wayland_subsurfaces.h"
#include "nightcap/metal/command.h"
#include "nightcap/metal/upscale.h"
#include "nightcap/perf/trace.h"

struct SDL_Window;

namespace nightcap::darwin::mtl {
namespace {

using namespace fnd;
using metal::Layer;

Class g_drawable_class;

// A layer without `layer` shares its window with one that presents, so it draws to `offscreen`.
struct LayerState {
    std::shared_ptr<Layer> layer;
    int window = 0;
    std::shared_ptr<metal::Texture> offscreen;
    graphics::ViewSurfaces::Child* child = nullptr;
    // Its surface could not be made: it stays offscreen.
    bool stuck = false;
    // The 3D view, as of the last `arrange`.
    bool scene = false;
};
struct DrawableState {
    Retained layer;
    Retained texture;
    std::shared_ptr<Layer::Drawable> drawable;
    int window = 0;
    // An offscreen drawable's presented handlers, run when the buffer presenting it completes.
    std::vector<std::shared_ptr<void>> handlers;
};

// Layers live in CALayer's own state, so their swapchains are kept here.
// Never destroyed: at exit the windows may already be gone.
std::mutex g_lock;
std::map<Id, LayerState>& g_layers = *new std::map<Id, LayerState>;
// VR's desktop view while the client draws only to the headset. It gives
// the window up when the client makes a layer of its own there.
LayerState& g_mirror = *new LayerState;
// Windows whose layers each present on a surface of their own, at their view's place.
std::map<int, std::unique_ptr<graphics::ViewSurfaces>>& g_split =
    *new std::map<int, std::unique_ptr<graphics::ViewSurfaces>>;

// Views painted by the CPU over a split window's layers.
struct PaintedView {
    int window = 0;
    graphics::ViewSurfaces::Child* child = nullptr;
};
std::map<Id, PaintedView>& g_painted = *new std::map<Id, PaintedView>;

// Set with the first split window, so view changes elsewhere cost nothing here.
std::atomic<bool> g_any_split{false};
// A split window may have to be cut to its picture.
std::atomic<bool> g_cut_due{false};

// Set when the process starts to exit. The Vulkan libraries were loaded
// after Nightcap's statics were made, so their exit handlers run first and
// nothing may call into them from then on.
std::atomic<bool> g_exiting{false};

// Registered once Vulkan is loaded, so it runs before Vulkan's exit handlers: the swapchains go
// while Vulkan still works, and before SDL closes the window system during static teardown.
void close_layers_at_exit() {
    close_layers(0);
    g_exiting.store(true);
}

std::uint32_t pixels(double value) { return value > 0 ? static_cast<std::uint32_t>(value) : 0; }

bool see_through(Id layer) { return host_displays() && ak::number_prop(layer, "opaque") == 0; }

double shown_area(Id layer) {
    if (ak::number_prop(layer, "hidden") != 0) return 0;
    const ak::Slot& size = ak::slot(layer, "drawableSize");
    return size.v[0] * size.v[1];
}

std::map<Id, LayerState>::iterator presenter(int window) {
    return std::find_if(g_layers.begin(), g_layers.end(), [&](const auto& entry) {
        return entry.second.window == window && entry.second.layer != nullptr;
    });
}

void ensure_exit_handler() {
    static std::once_flag once;
    std::call_once(once, [] { std::atexit(close_layers_at_exit); });
}

using LastPicture = graphics::ViewSurfaces::LastPicture;

// The Player keeps its one swapchain on X11.
std::unique_ptr<graphics::ViewSurfaces> open_surfaces(SDL_Window* window, bool opaque) {
    if (host_displays()) return graphics::ViewSurfaces::Open(window, opaque);
    return graphics::WaylandSubsurfaces::Open(window, opaque);
}

// The 3D view, or null. Studio makes its ribbon and panels just like it, so it is the largest layer in the main window;
// one that is hidden still counts.
Id scene_layer(int window) {
    if (is_kind(ak::window_for_backend(window), objc::class_named("NSPanel"))) return nullptr;
    Id largest = nullptr;
    double most = 0;
    for (const auto& [self, held] : g_layers) {
        if (held.window != window) continue;
        const ak::Slot& size = ak::slot(self, "drawableSize");
        if (const double area = size.v[0] * size.v[1]; area > most) largest = self, most = area;
    }
    return largest;
}

// Studio asks for every layer to be filled, but text and icons must not change size.
LastPicture last_of(const LayerState& held) { return held.scene ? LastPicture::kFills : LastPicture::kKeepsSize; }

void place(graphics::ViewSurfaces& surfaces, graphics::ViewSurfaces::Child& child, const ak::Rect& at,
           LastPicture last) {
    surfaces.Place(child, static_cast<int>(std::lround(at.origin.x)), static_cast<int>(std::lround(at.origin.y)),
                   static_cast<int>(std::lround(at.size.width)), static_cast<int>(std::lround(at.size.height)), last);
}

// Each surface of a split window at its view's place, stacked as the views are. A hidden view's surface is put out of
// sight rather than being destroyed, so it has its last frame when shown again without a redraw.
void arrange(int window, graphics::ViewSurfaces& surfaces) {
    std::vector<std::pair<std::vector<std::size_t>, graphics::ViewSurfaces::Child*>> shown;
    Id scene = scene_layer(window);
    for (auto& [self, held] : g_layers) {
        if (held.window != window) continue;
        held.scene = self == scene;
        ak::Rect at;
        if (held.child == nullptr || ak::layer_backend_window(self) != window || !ak::layer_place(self, at) ||
            shown_area(self) <= 0) {
            continue;
        }
        place(surfaces, *held.child, at, last_of(held));
        shown.emplace_back(ak::layer_depth(self), held.child);
    }
    for (const auto& [view, held] : g_painted) {
        ak::Rect at;
        if (held.window != window || ak::view_backend_window(view) != window || !ak::view_shown(view, at)) continue;
        place(surfaces, *held.child, at, LastPicture::kKeepsSize);
        shown.emplace_back(ak::view_depth(view), held.child);
    }
    std::ranges::sort(shown, {}, [](const auto& entry) -> const auto& { return entry.first; });
    std::vector<graphics::ViewSurfaces::Child*> over;
    for (const auto& entry : shown) over.push_back(entry.second);
    surfaces.Stack(over);
    surfaces.Refresh();
}

// In a split window: a surface of its own at its view's place, or offscreen while the view doesn't show.
LayerState* realize_child(Id self, Id device, int window, graphics::ViewSurfaces& surfaces, SDL_Window* sdl) {
    const auto keep = [&](LayerState held) { return &g_layers.emplace(self, std::move(held)).first->second; };
    ak::Rect at;
    if (!ak::layer_place(self, at) || shown_area(self) <= 0) return keep({nullptr, window, nullptr});
    graphics::ViewSurfaces::Child* child = surfaces.Add();
    if (child == nullptr) return keep({nullptr, window, nullptr, nullptr, true});
    place(surfaces, *child, at, LastPicture::kKeepsSize);
    surfaces.Refresh();
    const ak::Slot& size = ak::slot(self, "drawableSize");
    graphics::VulkanSwapchain::SurfaceTarget target = surfaces.Target(*child);
    target.width = std::max(pixels(size.v[0]), 1u);
    target.height = std::max(pixels(size.v[1]), 1u);
    child->opaque = !see_through(self);
    if (graphics::ViewSurfaces::MustCut(sdl)) {
        target.after_present = [note = std::move(target.after_present)] {
            if (note) note();
            g_cut_due.store(true, std::memory_order_release);
            appkit_backend().wake();
        };
    }
    auto layer = Layer::Create(device_of(device), sdl, &target, !see_through(self));
    if (!layer) {
        std::fprintf(stderr, "  [metal] layer surface: %s\n", layer.error().message.c_str());
        surfaces.Remove(child);
        return keep({nullptr, window, nullptr, nullptr, true});
    }
    ensure_exit_handler();
    LayerState* held = keep({std::move(*layer), window, nullptr, child});
    arrange(window, surfaces);
    return held;
}

void drop_view_pixels_unless(Id view, int window) {
    const std::lock_guard guard(g_lock);
    const auto held = g_painted.find(view);
    if (held == g_painted.end() || held->second.window == window) return;
    if (const auto split = g_split.find(held->second.window); split != g_split.end())
        split->second->Remove(held->second.child);
    g_painted.erase(held);
}

// The window's layers each get a surface of their own on their next drawable. Null where they can't.
graphics::ViewSurfaces* split_window(int window, SDL_Window* sdl, bool opaque) {
    auto surfaces = open_surfaces(sdl, opaque);
    if (!surfaces) return nullptr;
    for (auto it = g_layers.begin(); it != g_layers.end();) {
        if (it->second.window != window) {
            ++it;
            continue;
        }
        if (it->second.layer != nullptr) it->second.layer->Close();
        it = g_layers.erase(it);
    }
    g_any_split.store(true, std::memory_order_relaxed);
    return g_split.emplace(window, std::move(surfaces)).first->second.get();
}

void drop_child(Id self, LayerState& held) {
    if (held.layer != nullptr) held.layer->Close();
    if (held.child != nullptr) {
        if (const auto split = g_split.find(held.window); split != g_split.end()) split->second->Remove(held.child);
    }
    g_layers.erase(self);
}

// The layer's swapchain, made when its first drawable is asked for: only
// then is the layer sure to be on a view in a window.
LayerState* realize(Id self, Id device) {
    if (const auto it = g_layers.find(self); it != g_layers.end()) return &it->second;
    const int window = ak::layer_backend_window(self);
    perf::TraceScope trace(perf::ActiveProfileTrace(), "make layer surface", "window");
    trace.Arg("window", window);
    auto* sdl = static_cast<SDL_Window*>(appkit_backend().vulkan_window(window));
    if (const auto split = g_split.find(window); split != g_split.end()) {
        return realize_child(self, device, window, *split->second, sdl);
    }
    const auto shown = presenter(window);
    if (shown != g_layers.end() || (host_displays() && graphics::ViewSurfaces::MustCut(sdl))) {
        const bool had_layer = shown != g_layers.end();
        if (graphics::ViewSurfaces* const surfaces = split_window(window, sdl, ak::layer_window_opaque(self))) {
            if (had_layer) std::fputs("  [metal] the window's layers each present at their view's place\n", stderr);
            return realize_child(self, device, window, *surfaces, sdl);
        }
    }
    if (shown != g_layers.end()) {
        // Elsewhere one swapchain per surface (a second tearing-control object is a fatal Wayland protocol
        // error), so the window's largest visible layer presents and the others draw offscreen.
        static std::once_flag said;
        std::call_once(said, [] { std::fprintf(stderr, "  [metal] a second layer in one window draws offscreen\n"); });
        if (shown_area(self) <= shown_area(shown->first)) {
            return &g_layers.emplace(self, LayerState{nullptr, window, nullptr}).first->second;
        }
        shown->second.layer->Close();
        shown->second.layer = nullptr;
    }
    if (g_mirror.layer != nullptr && g_mirror.window == window) {
        g_mirror.layer->Close();
        g_mirror = {};
    }
    auto layer = Layer::Create(device_of(device), sdl, nullptr, !see_through(self) || ak::layer_window_opaque(self));
    if (!layer) {
        std::fprintf(stderr, "  [metal] nextDrawable: %s\n", layer.error().message.c_str());
        return nullptr;
    }
    ensure_exit_handler();
    const ak::Slot& size = ak::slot(self, "drawableSize");
    if (size.v[0] > 0 && size.v[1] > 0) (*layer)->SetDrawableSize(pixels(size.v[0]), pixels(size.v[1]));
    return &g_layers.emplace(self, LayerState{std::move(*layer), window, nullptr}).first->second;
}

// Remade only when the layer's size or pixel format changes.
std::shared_ptr<metal::Texture> offscreen_target(Id self, Id device, LayerState& held) {
    const ak::Slot& size = ak::slot(self, "drawableSize");
    metal::TextureDescriptor wanted;
    wanted.width = std::max(pixels(size.v[0]), 1u);
    wanted.height = std::max(pixels(size.v[1]), 1u);
    const auto format = static_cast<std::uint64_t>(ak::number_prop(self, "pixelFormat"));
    wanted.pixel_format = format != 0 ? format : metal::kPixelFormatBGRA8Unorm;
    wanted.usage = metal::kTextureUsageRenderTarget | metal::kTextureUsageShaderRead | metal::kTextureUsageShaderWrite;
    wanted.storage = metal::StorageMode::kPrivate;
    if (held.offscreen != nullptr) {
        const metal::TextureDescriptor& had = held.offscreen->descriptor();
        if (had.width == wanted.width && had.height == wanted.height && had.pixel_format == wanted.pixel_format) {
            return held.offscreen;
        }
    }
    auto made = metal::Texture::Create(device_of(device), wanted, true);
    if (!made) {
        std::fprintf(stderr, "  [metal] offscreen drawable: %s\n", made.error().message.c_str());
        return nullptr;
    }
    held.offscreen = std::move(*made);
    return held.offscreen;
}

// A layer goes with its view to another window. In a split window it also moves with the view, and is given up while
// the view doesn't show.
LayerState* follow_view(Id self, Id device, LayerState* held) {
    const auto split = g_split.find(held->window);
    const bool in_split = split != g_split.end();
    if ((!in_split || held->stuck) && !host_displays()) return held;
    if (const int window = ak::layer_backend_window(self); window != 0 && window != held->window) {
        const int left = held->window;
        const bool presented = held->layer != nullptr;
        drop_child(self, *held);
        // The window it left is free: that window's offscreen layers ask for it again on their next drawable.
        if (!in_split && presented)
            std::erase_if(g_layers, [&](const auto& entry) { return entry.second.window == left; });
        return realize(self, device);
    }
    if (!in_split || held->stuck) return held;
    ak::Rect at;
    const bool shows = ak::layer_place(self, at) && shown_area(self) > 0;
    if (shows != (held->child != nullptr)) {
        drop_child(self, *held);
        return realize(self, device);
    }
    if (held->child != nullptr) place(*split->second, *held->child, at, last_of(*held));
    split->second->Refresh();
    return held;
}

Id layer_next_drawable(Id self, Sel) {
    Id device = ak::object_prop(self, "device");
    if (device_of(device) == nullptr) return nullptr;
    texture_overrides_new_frame();
    perf::TraceScope trace(perf::ActiveProfileTrace(), "layer frame", "window");
    const std::lock_guard guard(g_lock);
    LayerState* held = realize(self, device);
    if (held != nullptr) held = follow_view(self, device, held);
    if (held == nullptr) return nullptr;
    trace.Arg("window", held->window);
    trace.Arg("width", static_cast<std::int64_t>(ak::slot(self, "drawableSize").v[0]));
    trace.Arg("height", static_cast<std::int64_t>(ak::slot(self, "drawableSize").v[1]));
    trace.Arg("shown", held->layer != nullptr);
    if (held->layer == nullptr) {
        std::shared_ptr<metal::Texture> target = offscreen_target(self, device, *held);
        if (target == nullptr) return nullptr;
        return keep(
            make(g_drawable_class,
                 new DrawableState{{objc::retain(self)}, {new_texture(device, target)}, nullptr, held->window, {}}));
    }
    auto drawable = held->layer->NextDrawable();
    if (!drawable) {
        std::fprintf(stderr, "  [metal] nextDrawable: %s\n", drawable.error().message.c_str());
        return nullptr;
    }
    if (*drawable == nullptr) return nullptr;
    Id texture = new_texture(device, (*drawable)->texture);
    return keep(make(g_drawable_class,
                     new DrawableState{{objc::retain(self)}, {texture}, std::move(*drawable), held->window, {}}));
}

void layer_set_drawable_size(Id self, Sel, ak::Size size) {
    ak::Slot& slot = ak::slot(self, "drawableSize");
    slot.v[0] = size.width;
    slot.v[1] = size.height;
    // The client makes its render targets before its first drawable, so before the layer exists.
    metal::NoteScreenSize(pixels(size.width), pixels(size.height));
    const std::lock_guard guard(g_lock);
    const auto it = g_layers.find(self);
    if (it == g_layers.end()) return;
    if (it->second.layer != nullptr) {
        it->second.layer->SetDrawableSize(pixels(size.width), pixels(size.height));
        return;
    }
    if (g_split.contains(it->second.window)) return;
    // Grown past the presenting layer: it takes the window on its next drawable.
    const auto shown = presenter(it->second.window);
    if (shown != g_layers.end() && shown_area(self) <= shown_area(shown->first)) return;
    if (shown != g_layers.end()) {
        shown->second.layer->Close();
        shown->second.layer = nullptr;
    }
    g_layers.erase(it);
}

void layer_dealloc(Id self, Sel) {
    ak::note_layer_opaque(self, true);
    {
        const std::lock_guard guard(g_lock);
        if (const auto it = g_layers.find(self); it != g_layers.end() && g_split.contains(it->second.window)) {
            drop_child(self, it->second);
        } else if (it != g_layers.end()) {
            const int window = it->second.window;
            const bool presented = it->second.layer != nullptr;
            if (presented) it->second.layer->Close();
            g_layers.erase(it);
            // The window is free: its offscreen layers ask for it again on their next drawable.
            if (presented) std::erase_if(g_layers, [&](const auto& entry) { return entry.second.window == window; });
        }
    }
    ak::ak_dealloc(self, nullptr);
}

Id drawable_texture(Id self, Sel) { return state<DrawableState>(self)->texture.object; }
Id drawable_layer(Id self, Sel) { return state<DrawableState>(self)->layer.object; }
double drawable_presented_time(Id self, Sel) {
    const DrawableState& held = *state<DrawableState>(self);
    return held.drawable != nullptr ? held.drawable->presented_time.load() : 0;
}

void drawable_add_presented(Id self, Sel, const void* block) {
    DrawableState& held = *state<DrawableState>(self);
    if (block == nullptr) return;
    static std::once_flag noted;
    std::call_once(noted,
                   [] { std::fprintf(stderr, "  [metal] the client watches presents with addPresentedHandler:\n"); });
    const std::shared_ptr<void> copy(block_copy(block), [](void* b) { block_release(b); });
    if (held.drawable == nullptr) {
        held.handlers.push_back(copy);
        return;
    }
    Layer::Drawable* const shown = held.drawable.get();
    held.drawable->presented.push_back([copy, shown, kept = objc::retain(self)](bool displayed) {
        attach_thread();
        if (displayed) {
            timespec media{};
            clock_gettime(kUptimeClock, &media);
            shown->presented_time.store(static_cast<double>(media.tv_sec) + static_cast<double>(media.tv_nsec) * 1e-9);
        }
        call_block<void>(copy.get(), kept);
        objc::release(kept);
    });
}

// -present with no command buffer: shown as it is.
void drawable_present(Id self, Sel) {
    const DrawableState& held = *state<DrawableState>(self);
    Id device = ak::object_prop(held.layer.object, "device");
    if (held.drawable == nullptr) {
        if (!held.handlers.empty()) {
            (void)run_now(device, [&](metal::CommandBuffer& commands) -> Result<void> {
                present_offscreen(self, commands);
                return {};
            });
        }
        return;
    }
    const Result<void> shown = run_now(device, [&](metal::CommandBuffer& commands) -> Result<void> {
        commands.PresentDrawable(held.drawable);
        return {};
    });
    if (!shown) {
        std::fprintf(stderr, "  [metal] present: %s\n", shown.error().message.c_str());
        return;
    }
    appkit_backend().presented(held.window);
}

}  // namespace

std::shared_ptr<Layer::Drawable> drawable_of(Id drawable) {
    return is_kind(drawable, g_drawable_class) ? state<DrawableState>(drawable)->drawable : nullptr;
}
int drawable_window(Id drawable) { return state<DrawableState>(drawable)->window; }

void present_offscreen(Id drawable, metal::CommandBuffer& commands) {
    if (!is_kind(drawable, g_drawable_class)) return;
    std::vector<std::shared_ptr<void>> handlers = std::exchange(state<DrawableState>(drawable)->handlers, {});
    if (handlers.empty()) return;
    commands.OnCompleted([handlers = std::move(handlers), kept = objc::retain(drawable)] {
        attach_thread();
        for (const std::shared_ptr<void>& handler : handlers) call_block<void>(handler.get(), kept);
        objc::release(kept);
    });
}

void close_layers(int window) {
    if (g_exiting.load()) return;
    const std::lock_guard guard(g_lock);
    for (auto& [layer, held] : g_layers) {
        if ((window == 0 || held.window == window) && held.layer != nullptr) held.layer->Close();
    }
    // Their surfaces go before SDL destroys the window's.
    for (auto split = g_split.begin(); split != g_split.end();) {
        if (window != 0 && split->first != window) {
            ++split;
            continue;
        }
        for (auto& [layer, held] : g_layers) {
            if (held.window != split->first || held.child == nullptr) continue;
            split->second->Remove(held.child);
            held.child = nullptr;
        }
        std::erase_if(g_painted, [&](const auto& entry) {
            if (entry.second.window != split->first) return false;
            split->second->Remove(entry.second.child);
            return true;
        });
        split = g_split.erase(split);
    }
    if (g_mirror.layer != nullptr && (window == 0 || g_mirror.window == window)) {
        g_mirror.layer->Close();
        g_mirror = {};
    }
}

void forget_layers(int window) {
    if (g_exiting.load()) return;
    const std::lock_guard guard(g_lock);
    std::erase_if(g_layers, [&](const auto& entry) { return entry.second.window == window; });
}

graphics::PaintResult present_window_pixels(int window, const std::uint32_t* pixels, int width, int height,
                                            std::size_t stride, const graphics::Damage& damage, bool opaque) {
    if (g_exiting.load()) return graphics::PaintResult::kFailed;
    perf::TraceScope trace(perf::ActiveProfileTrace(), "present window pixels", "window");
    trace.Arg("window", window);
    trace.Arg("width", width);
    trace.Arg("height", height);
    const std::lock_guard guard(g_lock);
    const auto split = g_split.find(window);
    graphics::ViewSurfaces* surfaces = split != g_split.end() ? split->second.get() : nullptr;
    if (surfaces == nullptr) {
        // A page can't show while one layer has the whole window.
        if (presenter(window) != g_layers.end() && !ak::shows_overlay(window)) return graphics::PaintResult::kFailed;
        surfaces = split_window(window, static_cast<SDL_Window*>(appkit_backend().vulkan_window(window)), opaque);
        if (surfaces == nullptr) return graphics::PaintResult::kFailed;
    }
    g_cut_due.store(true, std::memory_order_release);
    return surfaces->Paint(pixels, width, height, stride, damage, opaque);
}

void present_view_pixels(Id view, int window, const std::uint32_t* pixels, int width, int height, std::size_t stride,
                         const graphics::Damage& damage, bool opaque) {
    if (g_exiting.load()) return;
    perf::TraceScope trace(perf::ActiveProfileTrace(), "present view pixels", "window");
    trace.Arg("window", window);
    trace.Arg("width", width);
    trace.Arg("height", height);
    drop_view_pixels_unless(view, window);
    const std::lock_guard guard(g_lock);
    const auto split = g_split.find(window);
    if (split == g_split.end()) return;
    auto held = g_painted.find(view);
    if (held == g_painted.end()) {
        graphics::ViewSurfaces::Child* const child = split->second->Add();
        if (child == nullptr) return;
        held = g_painted.emplace(view, PaintedView{window, child}).first;
    }
    arrange(window, *split->second);
    split->second->PaintChild(*held->second.child, pixels, width, height, stride, damage, opaque);
}

void drop_view_pixels(Id view) {
    if (!g_exiting.load()) drop_view_pixels_unless(view, 0);
}

std::shared_ptr<metal::Texture> mirror_target(Id buffer) {
    if (g_exiting.load()) return nullptr;
    Id window = ak::main_window();
    const int backend = window != nullptr ? ak::S(window).backend_id : 0;
    Id device = shared_device();
    if (backend == 0 || device_of(device) == nullptr) return nullptr;
    std::shared_ptr<Layer> layer;
    {
        const std::lock_guard guard(g_lock);
        for (const auto& [id, held] : g_layers) {
            if (held.window == backend) return nullptr;
        }
        if (g_mirror.layer == nullptr || g_mirror.window != backend) {
            if (g_mirror.layer != nullptr) g_mirror.layer->Close();
            g_mirror = {};
            auto* sdl = static_cast<SDL_Window*>(appkit_backend().vulkan_window(backend));
            auto made = Layer::Create(device_of(device), sdl);
            if (!made) {
                static std::once_flag said;
                std::call_once(said, [&] {
                    std::fprintf(stderr, "  [metal] VR desktop view: %s\n", made.error().message.c_str());
                });
                return nullptr;
            }
            static std::once_flag once;
            std::call_once(once, [] { std::atexit(close_layers_at_exit); });
            g_mirror = {std::move(*made), backend, nullptr};
        }
        layer = g_mirror.layer;
    }
    // No client sets this layer's size, and a Wayland swapchain never goes
    // out of date by itself, so follow the window.
    int x = 0, y = 0, width = 0, height = 0;
    appkit_backend().get_frame(backend, x, y, width, height);
    const double scale = appkit_backend().window_scale(backend);
    layer->SetDrawableSize(pixels(width * scale), pixels(height * scale));
    // Never wait on the window here: this runs inside the headset's frame, and
    // a monitor slower than the headset would hold it back. No free image just
    // skips this desktop frame.
    auto drawable = layer->NextDrawable(false);
    if (!drawable || *drawable == nullptr) return nullptr;
    std::shared_ptr<metal::Texture> texture = (*drawable)->texture;
    if (!present_on(buffer, std::move(*drawable), backend)) return nullptr;
    return texture;
}

void expose_window(int window) {
    if (g_exiting.load()) return;
    const std::lock_guard guard(g_lock);
    const auto split = g_split.find(window);
    if (split == g_split.end()) return;
    for (auto& [self, held] : g_layers) {
        ak::Rect at;
        if (held.window == window && held.child != nullptr && ak::layer_place(self, at)) {
            place(*split->second, *held.child, at, last_of(held));
        }
    }
    split->second->Refresh(true);
}

std::vector<Id> layers_over_window() {
    const std::lock_guard guard(g_lock);
    std::vector<Id> shown;
    for (const auto& [window, surfaces] : g_split) {
        for (const graphics::ViewSurfaces::Child* child : surfaces->Over()) {
            for (const auto& [self, held] : g_layers) {
                if (held.child == child) shown.push_back(self);
            }
            for (const auto& [view, held] : g_painted) {
                if (held.child == child) shown.push_back(view);
            }
        }
    }
    return shown;
}

void sync_layers() {
    if (g_exiting.load() || !g_any_split.load(std::memory_order_relaxed)) return;
    const std::lock_guard guard(g_lock);
    for (const auto& [window, surfaces] : g_split) arrange(window, *surfaces);
}

bool cut_windows() {
    if (g_exiting.load() || !g_cut_due.load(std::memory_order_relaxed)) return false;
    const std::lock_guard guard(g_lock);
    g_cut_due.store(false, std::memory_order_release);
    bool again = false;
    for (const auto& [window, surfaces] : g_split) again = surfaces->Cut() || again;
    if (again) g_cut_due.store(true, std::memory_order_release);
    return again;
}

void settle_frames() {
    if (g_exiting.load()) return;
    metal::Layer::DrainFrames();
}

void add_layer_methods(Builder& metal_layer) {
    metal_layer.method("nextDrawable", layer_next_drawable)
        .method("setDrawableSize:", layer_set_drawable_size)
        .method("dealloc", layer_dealloc);
}

void define_layer_classes() {
    Builder drawable = object_class("NightcapCAMetalDrawable", &dealloc<DrawableState>);
    drawable.method("texture", drawable_texture)
        .method("layer", drawable_layer)
        .method("present", drawable_present)
        .method("presentedTime", drawable_presented_time)
        .method("addPresentedHandler:", drawable_add_presented);
    g_drawable_class = drawable.finish();
}

}  // namespace nightcap::darwin::mtl
