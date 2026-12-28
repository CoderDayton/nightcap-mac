// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "registry.h"

// No Kerberos: GSS_S_UNAVAILABLE with cleared outputs makes Qt drop Negotiate for the next scheme.

namespace nightcap::darwin {
namespace {

using OM_uint32 = std::uint32_t;

constexpr OM_uint32 kComplete = 0;
constexpr OM_uint32 kUnavailable = 16u << 16;

// gss_buffer_desc; Apple's #pragma pack(2) leaves these two fields where they are.
struct Buffer {
    std::size_t length;
    void* value;
};

void clear(OM_uint32* minor) {
    if (minor != nullptr) *minor = 0;
}
void clear(Buffer* buffer) {
    if (buffer != nullptr) *buffer = {};
}
template <typename T>
void clear(T** handle) {
    if (handle != nullptr) *handle = nullptr;
}

OM_uint32 import_name(OM_uint32* minor, const Buffer*, const void*, void** name) {
    clear(minor);
    clear(name);
    return kUnavailable;
}
OM_uint32 acquire_cred(OM_uint32* minor, const void*, OM_uint32, const void*, int, void** cred, void** mechs,
                       OM_uint32* time) {
    clear(minor);
    clear(cred);
    clear(mechs);
    if (time != nullptr) *time = 0;
    return kUnavailable;
}
OM_uint32 init_sec_context(OM_uint32* minor, const void*, void** context, const void*, const void*, OM_uint32,
                           OM_uint32, const void*, const Buffer*, void** mech, Buffer* token, OM_uint32* flags,
                           OM_uint32* time) {
    clear(minor);
    clear(mech);
    clear(token);
    if (context != nullptr) *context = nullptr;
    if (flags != nullptr) *flags = 0;
    if (time != nullptr) *time = 0;
    return kUnavailable;
}
OM_uint32 display_status(OM_uint32* minor, OM_uint32, int, const void*, OM_uint32* more, Buffer* text) {
    clear(minor);
    if (more != nullptr) *more = 0;
    if (text == nullptr) return kComplete;
    static constexpr char kMessage[] = "Kerberos is not available";
    text->value = std::malloc(sizeof kMessage);
    if (text->value == nullptr) return kUnavailable;
    std::memcpy(text->value, kMessage, sizeof kMessage);
    text->length = sizeof kMessage - 1;
    return kComplete;
}
OM_uint32 release_buffer(OM_uint32* minor, Buffer* buffer) {
    clear(minor);
    if (buffer != nullptr) {
        std::free(buffer->value);
        *buffer = {};
    }
    return kComplete;
}
OM_uint32 release_handle(OM_uint32* minor, void** handle) {
    clear(minor);
    clear(handle);
    return kComplete;
}
OM_uint32 delete_sec_context(OM_uint32* minor, void** context, Buffer* token) {
    clear(minor);
    clear(context);
    clear(token);
    return kComplete;
}

}  // namespace

void register_gss(loader::HostLibrary& library) {
    define(library, "_gss_import_name", &import_name);
    define(library, "_gss_acquire_cred", &acquire_cred);
    define(library, "_gss_init_sec_context", &init_sec_context);
    define(library, "_gss_display_status", &display_status);
    define(library, "_gss_release_buffer", &release_buffer);
    define(library, "_gss_release_name", &release_handle);
    define(library, "_gss_release_cred", &release_handle);
    define(library, "_gss_delete_sec_context", &delete_sec_context);
}

}  // namespace nightcap::darwin
