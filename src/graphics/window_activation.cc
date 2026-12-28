// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/window_activation.h"

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#include <string_view>

#include "wayland_client.h"

namespace nightcap::graphics {
namespace {

using wl::Interface;
using wl::Message;
using wl::Proxy;

const Interface* g_no_types[2] = {nullptr, nullptr};
const Message kActivationRequests[] = {
    {"destroy", "", nullptr}, {"get_activation_token", "n", g_no_types}, {"activate", "so", g_no_types}};
const Interface kActivation{"xdg_activation_v1", 1, 3, kActivationRequests, 0, nullptr};
constexpr std::uint32_t kActivate = 2;

struct Found {
    const wl::Wayland& w;
    Proxy* activation = nullptr;
};

void Global(void* data, Proxy* registry, std::uint32_t name, const char* interface, std::uint32_t) {
    auto* const found = static_cast<Found*>(data);
    if (found->activation != nullptr || std::string_view(interface) != kActivation.name) return;
    found->activation = found->w.marshal(registry, 0, &kActivation, 1, 0, name, kActivation.name, 1U, nullptr);
}
void GlobalGone(void*, Proxy*, std::uint32_t) {}

}  // namespace

bool ActivateWindow(SDL_Window* window, const std::string& token) {
    if (window == nullptr || token.empty()) return false;
    const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
    auto* const display =
        static_cast<Proxy*>(SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
    auto* const surface =
        static_cast<Proxy*>(SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
    const wl::Wayland* const w = display != nullptr && surface != nullptr ? wl::Load() : nullptr;
    if (w == nullptr) return false;

    // A queue of its own, so waiting for the answer runs none of SDL's events.
    wl::Queue* const queue = w->create_queue(display);
    Proxy* const wrapper = w->create_wrapper(display);
    if (queue == nullptr || wrapper == nullptr) {
        if (wrapper != nullptr) w->destroy_wrapper(wrapper);
        if (queue != nullptr) w->destroy_queue(queue);
        return false;
    }
    w->set_queue(wrapper, queue);
    Proxy* const registry = w->marshal(wrapper, 1, w->registry, w->version(wrapper), 0, nullptr);
    static void (*events[])(void) = {
        reinterpret_cast<void (*)(void)>(&Global), reinterpret_cast<void (*)(void)>(&GlobalGone)};
    Found found{*w};
    if (registry != nullptr && w->add_listener(registry, events, &found) == 0) w->roundtrip_queue(display, queue);
    const bool activates = found.activation != nullptr;
    if (activates) {
        w->marshal(found.activation, kActivate, nullptr, 1, 0, token.c_str(), surface);
        w->Destroy(found.activation, 0);
    }
    if (registry != nullptr) w->Destroy(registry, -1);
    w->destroy_wrapper(wrapper);
    w->destroy_queue(queue);
    w->flush(display);
    return activates;
}

}  // namespace nightcap::graphics
