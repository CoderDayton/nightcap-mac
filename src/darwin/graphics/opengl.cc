// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/opengl.h"

#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
#include "opengl_textures.h"
#endif

namespace nightcap::darwin {
namespace {

const char* const kNames[] = {
#define GL(name) #name,
#include "opengl_functions.inc"
#undef GL
};
constexpr std::size_t kCount = sizeof kNames / sizeof kNames[0];
constexpr std::size_t kStubSize = 8;

// One page of stubs, one of slots. A stub is `jmp *slot(%rip)`, so the host driver
// receives the caller's registers untouched; both ABIs are System V x86-64.
std::uint8_t* g_stubs = nullptr;
void** g_slots = nullptr;

std::uint64_t unready() { return 0; }

using ShaderSourceFn = void (*)(unsigned, int, const char* const*, const int*);
ShaderSourceFn g_real_shader_source = nullptr;
void (*g_real_compile)(unsigned) = nullptr;
void (*g_get_shaderiv)(unsigned, unsigned, int*) = nullptr;
void (*g_get_info_log)(unsigned, int, int*, char*) = nullptr;
std::mutex g_dump_lock;
std::map<unsigned, std::string> g_dump_paths;

// GLSL 1.50 has no implicit int to uint. The client's cross-compiled shaders index
// constant buffers with `uintExpr * 1 + 0`, which Apple's compiler accepts.
void make_indices_unsigned(std::string& text) {
    static constexpr std::string_view kFrom = "u) * 1 + 0]";
    static constexpr std::string_view kTo = "u) * 1u + 0u]";
    for (std::size_t at = text.find(kFrom); at != std::string::npos; at = text.find(kFrom, at + kTo.size())) {
        if (at > 0 && text[at - 1] >= '0' && text[at - 1] <= '9') text.replace(at, kFrom.size(), kTo);
    }
}

// Rewrites the source, then NIGHTCAP_GL_DUMP_SHADERS=<dir> saves it to <dir>/<n>-<id>.glsl.
void patched_shader_source(unsigned shader, int count, const char* const* strings, const int* lengths) {
    static std::atomic<unsigned> serial{0};
    std::string text;
    for (int i = 0; strings != nullptr && i < count; ++i) {
        if (strings[i] == nullptr) continue;
        const std::size_t size =
            lengths != nullptr && lengths[i] >= 0 ? static_cast<std::size_t>(lengths[i]) : std::strlen(strings[i]);
        text.append(strings[i], size);
    }
    make_indices_unsigned(text);
    if (const char* dir = std::getenv("NIGHTCAP_GL_DUMP_SHADERS")) {
        const std::string path =
            std::string(dir) + "/" + std::to_string(serial++) + "-" + std::to_string(shader) + ".glsl";
        if (std::FILE* file = std::fopen(path.c_str(), "wb")) {
            std::fwrite(text.data(), 1, text.size(), file);
            std::fclose(file);
            const std::lock_guard guard(g_dump_lock);
            g_dump_paths[shader] = path;
        }
    }
    const char* joined = text.c_str();
    const int length = static_cast<int>(text.size());
    g_real_shader_source(shader, 1, &joined, &length);
}

void build_stubs() {
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    const std::size_t stub_bytes = (kCount * kStubSize + page - 1) / page * page;
    const std::size_t slot_bytes = (kCount * sizeof(void*) + page - 1) / page * page;
    void* memory = mmap(nullptr, stub_bytes + slot_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) {
        std::perror("nightcap: OpenGL stubs");
        std::abort();
    }
    g_stubs = static_cast<std::uint8_t*>(memory);
    g_slots = reinterpret_cast<void**>(g_stubs + stub_bytes);
    for (std::size_t i = 0; i < kCount; ++i) {
        g_slots[i] = reinterpret_cast<void*>(&unready);
        std::uint8_t* stub = g_stubs + i * kStubSize;
        const auto displacement = static_cast<std::int32_t>(reinterpret_cast<std::uint8_t*>(&g_slots[i]) - (stub + 6));
        stub[0] = 0xff;
        stub[1] = 0x25;
        std::memcpy(stub + 2, &displacement, sizeof displacement);
        stub[6] = 0xcc;
        stub[7] = 0xcc;
    }
    mprotect(g_stubs, stub_bytes, PROT_READ | PROT_EXEC);
}

// Failed compiles get a .fail suffix and the driver's log in a .log file.
void dump_compile(unsigned shader) {
    g_real_compile(shader);
    int ok = 1;
    if (g_get_shaderiv != nullptr) g_get_shaderiv(shader, 0x8b81, &ok);
    if (ok != 0 || g_get_info_log == nullptr) return;
    std::string path;
    {
        const std::lock_guard guard(g_dump_lock);
        const auto found = g_dump_paths.find(shader);
        if (found == g_dump_paths.end()) return;
        path = found->second;
    }
    char log[4096] = {};
    g_get_info_log(shader, sizeof log - 1, nullptr, log);
    if (std::FILE* file = std::fopen((path + ".log").c_str(), "wb")) {
        std::fputs(log, file);
        std::fclose(file);
    }
}

}  // namespace

loader::HostLibrary make_opengl() {
    static std::once_flag once;
    std::call_once(once, build_stubs);
    loader::HostLibrary library{std::string(kOpenGLInstallName)};
    for (std::size_t i = 0; i < kCount; ++i) library.define(std::string("_") + kNames[i], g_stubs + i * kStubSize);
    return library;
}

void bind_opengl(void* (*lookup)(const char* name)) {
    if (g_slots == nullptr) return;
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    const bool textures = load_gl_texture_hooks(lookup);
#endif
    for (std::size_t i = 0; i < kCount; ++i) {
        void* address = lookup(kNames[i]);
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
        if (void* hook = textures && address != nullptr ? gl_texture_hook(kNames[i]) : nullptr) address = hook;
#endif
        if (address != nullptr && std::strcmp(kNames[i], "glShaderSource") == 0) {
            g_real_shader_source = reinterpret_cast<ShaderSourceFn>(address);
            address = reinterpret_cast<void*>(&patched_shader_source);
        }
        if (address != nullptr && std::getenv("NIGHTCAP_GL_DUMP_SHADERS") != nullptr) {
            if (std::strcmp(kNames[i], "glCompileShader") == 0) {
                g_real_compile = reinterpret_cast<void (*)(unsigned)>(address);
                address = reinterpret_cast<void*>(&dump_compile);
            } else if (std::strcmp(kNames[i], "glGetShaderiv") == 0) {
                g_get_shaderiv = reinterpret_cast<void (*)(unsigned, unsigned, int*)>(address);
            } else if (std::strcmp(kNames[i], "glGetShaderInfoLog") == 0) {
                g_get_info_log = reinterpret_cast<void (*)(unsigned, int, int*, char*)>(address);
            }
        }
        g_slots[i] = address != nullptr ? address : reinterpret_cast<void*>(&unready);
    }
}

}  // namespace nightcap::darwin
