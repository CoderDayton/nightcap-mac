// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_GRAPHICS_WAYLAND_CLIENT_H_
#define NIGHTCAP_SRC_GRAPHICS_WAYLAND_CLIENT_H_

#include <cstddef>
#include <cstdint>

namespace nightcap::graphics::wl {

// libwayland-client's stable ABI. SDL loads the library at run time, so Nightcap does the same and links nothing.
struct Proxy;
struct Queue;
struct Interface;
struct Message {
    const char* name;
    const char* signature;
    const Interface** types;
};
struct Interface {
    const char* name;
    int version;
    int method_count;
    const Message* methods;
    int event_count;
    const Message* events;
};

constexpr std::uint32_t kDestroy = 1;
constexpr std::uint32_t kArgb8888 = 0, kXrgb8888 = 1;

// Memory shared with the compositor. The pool is destroyed once its buffers are made; the mapping is the caller's.
struct Pool {
    Proxy* pool = nullptr;
    std::byte* pixels = nullptr;
};

struct Wayland {
    Queue* (*create_queue)(Proxy*);
    void (*destroy_queue)(Queue*);
    Proxy* (*create_wrapper)(Proxy*);
    void (*destroy_wrapper)(Proxy*);
    void (*set_queue)(Proxy*, Queue*);
    Proxy* (*marshal)(Proxy*, std::uint32_t, const Interface*, std::uint32_t, std::uint32_t, ...);
    int (*add_listener)(Proxy*, void (**)(void), void*);
    int (*roundtrip_queue)(Proxy*, Queue*);
    int (*dispatch_queue_pending)(Proxy*, Queue*);
    int (*flush)(Proxy*);
    std::uint32_t (*version)(Proxy*);
    void* (*user_data)(Proxy*);
    void (*destroy_proxy)(Proxy*);
    const Interface* registry;
    const Interface* callback;
    const Interface* compositor;
    const Interface* subcompositor;
    const Interface* surface;
    const Interface* subsurface;
    const Interface* region;
    const Interface* shm;
    const Interface* shm_pool;
    const Interface* buffer;
    const Interface* seat;
    const Interface* keyboard;
    const Interface* pointer;
    const Interface* data_manager;
    const Interface* data_device;
    const Interface* data_source;

    // Sends the destructor request `opcode`; below 0, for an interface without one, only the client's proxy goes.
    void Destroy(Proxy* proxy, int opcode) const;
    Pool OpenPool(Proxy* shm, std::size_t size) const;
    Proxy* MakeBuffer(Proxy* pool, std::size_t offset, int width, int height, std::uint32_t format) const;
};

// Null when the library is missing or too old.
const Wayland* Load();

}  // namespace nightcap::graphics::wl

#endif
