// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "nightcap/darwin/opengl.h"

namespace nightcap::darwin {
namespace {

int fake_get_error() { return 0x505; }
double fake_clear_depth(double depth, int scale) { return depth * scale; }

std::string g_source;
int g_count = 0;
void fake_shader_source(unsigned, int count, const char* const* strings, const int* lengths) {
    g_count = count;
    g_source.assign(strings[0], static_cast<std::size_t>(lengths[0]));
}

void* lookup_shader(const char* name) {
    return std::strcmp(name, "glShaderSource") == 0 ? reinterpret_cast<void*>(&fake_shader_source) : nullptr;
}

void* lookup(const char* name) {
    if (std::strcmp(name, "glGetError") == 0) return reinterpret_cast<void*>(&fake_get_error);
    if (std::strcmp(name, "glClearDepth") == 0) return reinterpret_cast<void*>(&fake_clear_depth);
    return nullptr;
}

TEST(DarwinOpenGL, ExportsTheImportedAndLookedUpFunctions) {
    const loader::HostLibrary library = make_opengl();
    for (const char* name :
         {"_glGetString", "_glViewport", "_glGenBuffers", "_glGetInteger64i_v", "_glFramebufferTexture"}) {
        EXPECT_TRUE(library.find(name)) << name;
    }
}

TEST(DarwinOpenGL, UnboundFunctionsReturnZeroThenForwardArguments) {
    const loader::HostLibrary library = make_opengl();
    const auto get_error = reinterpret_cast<int (*)()>(*library.find("_glGetError"));
    const auto clear_depth = reinterpret_cast<double (*)(double, int)>(*library.find("_glClearDepth"));
    bind_opengl([](const char*) -> void* { return nullptr; });
    EXPECT_EQ(get_error(), 0);
    bind_opengl(lookup);
    EXPECT_EQ(get_error(), 0x505);
    EXPECT_DOUBLE_EQ(clear_depth(1.5, 4), 6.0);
}

TEST(DarwinOpenGL, ShaderSourceGetsUnsignedConstantBufferIndices) {
    const loader::HostLibrary library = make_opengl();
    const auto shader_source =
        reinterpret_cast<void (*)(unsigned, int, const char* const*, const int*)>(*library.find("_glShaderSource"));
    bind_opengl(lookup_shader);
    const char* parts[] = {"a = CB[(x & 63u) * 1 + 0];", " b = CB[(i) * 1 + 0]; c = CB[(y & 3u) * 1 + 0];"};
    const int lengths[] = {-1, -1};
    shader_source(7, 2, parts, lengths);
    EXPECT_EQ(g_count, 1);
    EXPECT_EQ(g_source, "a = CB[(x & 63u) * 1u + 0u]; b = CB[(i) * 1 + 0]; c = CB[(y & 3u) * 1u + 0u];");
}

}  // namespace
}  // namespace nightcap::darwin
