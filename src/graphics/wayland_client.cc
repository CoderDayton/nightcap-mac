// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "wayland_client.h"

#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>

namespace nightcap::graphics::wl {
namespace {

template <typename T>
bool load(void* library, const char* name, T& out) {
    out = reinterpret_cast<T>(dlsym(library, name));
    return out != nullptr;
}

}  // namespace

const Wayland* Load() {
    static const Wayland* const loaded = []() -> const Wayland* {
        void* library = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) return nullptr;
        static Wayland w{};
        const bool all =
            load(library, "wl_display_create_queue", w.create_queue) &&
            load(library, "wl_event_queue_destroy", w.destroy_queue) &&
            load(library, "wl_proxy_create_wrapper", w.create_wrapper) &&
            load(library, "wl_proxy_wrapper_destroy", w.destroy_wrapper) &&
            load(library, "wl_proxy_set_queue", w.set_queue) && load(library, "wl_proxy_marshal_flags", w.marshal) &&
            load(library, "wl_proxy_add_listener", w.add_listener) &&
            load(library, "wl_display_roundtrip_queue", w.roundtrip_queue) &&
            load(library, "wl_display_dispatch_queue_pending", w.dispatch_queue_pending) &&
            load(library, "wl_display_flush", w.flush) && load(library, "wl_proxy_get_version", w.version) &&
            load(library, "wl_proxy_get_user_data", w.user_data) &&
            load(library, "wl_proxy_destroy", w.destroy_proxy) && load(library, "wl_registry_interface", w.registry) &&
            load(library, "wl_callback_interface", w.callback) &&
            load(library, "wl_compositor_interface", w.compositor) &&
            load(library, "wl_subcompositor_interface", w.subcompositor) &&
            load(library, "wl_surface_interface", w.surface) &&
            load(library, "wl_subsurface_interface", w.subsurface) && load(library, "wl_region_interface", w.region) &&
            load(library, "wl_shm_interface", w.shm) && load(library, "wl_shm_pool_interface", w.shm_pool) &&
            load(library, "wl_buffer_interface", w.buffer) && load(library, "wl_seat_interface", w.seat) &&
            load(library, "wl_keyboard_interface", w.keyboard) && load(library, "wl_pointer_interface", w.pointer) &&
            load(library, "wl_data_device_manager_interface", w.data_manager) &&
            load(library, "wl_data_device_interface", w.data_device) &&
            load(library, "wl_data_source_interface", w.data_source);
        return all ? &w : nullptr;
    }();
    return loaded;
}

void Wayland::Destroy(Proxy* proxy, int opcode) const {
    if (opcode >= 0) {
        marshal(proxy, static_cast<std::uint32_t>(opcode), nullptr, version(proxy), kDestroy);
    } else {
        destroy_proxy(proxy);
    }
}

Pool Wayland::OpenPool(Proxy* shm_global, std::size_t size) const {
    const int fd = memfd_create("nightcap-window-fill", MFD_CLOEXEC);
    if (fd < 0) return {};
    void* pixels = MAP_FAILED;
    if (ftruncate(fd, static_cast<off_t>(size)) == 0) {
        pixels = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    }
    Pool made;
    if (pixels != MAP_FAILED) {
        made.pool =
            marshal(shm_global, 0, shm_pool, version(shm_global), 0, nullptr, fd, static_cast<std::int32_t>(size));
        if (made.pool != nullptr) {
            made.pixels = static_cast<std::byte*>(pixels);
        } else {
            munmap(pixels, size);
        }
    }
    close(fd);
    return made;
}

Proxy* Wayland::MakeBuffer(Proxy* pool, std::size_t offset, int width, int height, std::uint32_t format) const {
    return marshal(pool, 0, buffer, version(pool), 0, nullptr, static_cast<std::int32_t>(offset), width, height,
                   width * 4, format);
}

}  // namespace nightcap::graphics::wl
