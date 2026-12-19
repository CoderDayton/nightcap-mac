// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "nightcap/darwin/opengl.h"

#if NIGHTCAP_TEST_TEXTURE_OVERRIDES
#include <unistd.h>

#include <filesystem>
#include <map>
#include <memory>
#include <vector>

#include "catalog.h"
#include "nightcap/darwin/texture_overrides.h"
#include "nightcap/graphics/texture_override.h"
#include "png_io.h"
#endif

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

#if NIGHTCAP_TEST_TEXTURE_OVERRIDES
// A driver that remembers which texture each call landed on.
struct FakeTexture {
    std::vector<std::pair<int, int>> levels;
    std::uint8_t first_texel = 0;
    std::map<unsigned, float> params;
    int sub_uploads = 0;
    bool deleted = false;
};
struct FakeDriver {
    unsigned unit = 0;
    std::map<unsigned, unsigned> bound;
    std::map<unsigned, FakeTexture> textures;
    unsigned next = 100;
    FakeTexture& current() { return textures[bound[unit]]; }
} g_gl;

void fake_active(unsigned unit) { g_gl.unit = unit - 0x84c0; }
void fake_bind(unsigned, unsigned name) { g_gl.bound[g_gl.unit] = name; }
void fake_gen(int count, unsigned* names) {
    for (int i = 0; i < count; ++i) names[i] = g_gl.next++;
}
void fake_delete(int count, const unsigned* names) {
    for (int i = 0; i < count; ++i) g_gl.textures[names[i]].deleted = true;
}
void fake_storage(unsigned, int, unsigned, int, int) {}
void fake_image(unsigned, int level, int, int width, int height, int, unsigned, unsigned, const void* data) {
    FakeTexture& texture = g_gl.current();
    texture.levels.resize(std::max<std::size_t>(texture.levels.size(), static_cast<std::size_t>(level) + 1));
    texture.levels[static_cast<std::size_t>(level)] = {width, height};
    if (level == 0 && data != nullptr) texture.first_texel = *static_cast<const std::uint8_t*>(data);
}
void fake_compressed_image(unsigned, int, unsigned, int, int, int, int, const void*) {}
void fake_sub(unsigned, int, int, int, int, int, unsigned, unsigned, const void*) { ++g_gl.current().sub_uploads; }
void fake_compressed_sub(unsigned, int, int, int, int, int, unsigned, int, const void*) {}
void fake_parameteri(unsigned, unsigned name, int value) { g_gl.current().params[name] = static_cast<float>(value); }
void fake_parameterf(unsigned, unsigned name, float value) { g_gl.current().params[name] = value; }
void fake_parameterfv(unsigned, unsigned name, const float* value) { g_gl.current().params[name] = *value; }
void fake_get_parameterfv(unsigned, unsigned name, float* value) { *value = g_gl.current().params[name]; }
void fake_get_integerv(unsigned, int* value) { *value = 0; }
void fake_pixel_storei(unsigned, int) {}
void fake_bind_buffer(unsigned, unsigned) {}
void fake_generate_mipmap(unsigned) {}
void fake_copy_sub(unsigned, int, int, int, int, int, int, int) {}
void fake_get_image(unsigned, int, unsigned, unsigned, void*) {}

void* lookup_textures(const char* name) {
    static const std::map<std::string, void*, std::less<>> kFakes{
        {"glActiveTexture", reinterpret_cast<void*>(&fake_active)},
        {"glBindTexture", reinterpret_cast<void*>(&fake_bind)},
        {"glGenTextures", reinterpret_cast<void*>(&fake_gen)},
        {"glDeleteTextures", reinterpret_cast<void*>(&fake_delete)},
        {"glTexStorage2D", reinterpret_cast<void*>(&fake_storage)},
        {"glTexImage2D", reinterpret_cast<void*>(&fake_image)},
        {"glCompressedTexImage2D", reinterpret_cast<void*>(&fake_compressed_image)},
        {"glTexSubImage2D", reinterpret_cast<void*>(&fake_sub)},
        {"glCompressedTexSubImage2D", reinterpret_cast<void*>(&fake_compressed_sub)},
        {"glTexParameteri", reinterpret_cast<void*>(&fake_parameteri)},
        {"glTexParameterf", reinterpret_cast<void*>(&fake_parameterf)},
        {"glTexParameterfv", reinterpret_cast<void*>(&fake_parameterfv)},
        {"glGetTexParameterfv", reinterpret_cast<void*>(&fake_get_parameterfv)},
        {"glGetIntegerv", reinterpret_cast<void*>(&fake_get_integerv)},
        {"glPixelStorei", reinterpret_cast<void*>(&fake_pixel_storei)},
        {"glBindBuffer", reinterpret_cast<void*>(&fake_bind_buffer)},
        {"glGenerateMipmap", reinterpret_cast<void*>(&fake_generate_mipmap)},
        {"glCopyTexSubImage2D", reinterpret_cast<void*>(&fake_copy_sub)},
        {"glGetTexImage", reinterpret_cast<void*>(&fake_get_image)},
    };
    const auto found = kFakes.find(name);
    return found != kFakes.end() ? found->second : nullptr;
}

// The client's upload path: bind on unit 0, allocate, fill level 0, unbind. A later bind draws the override
// while uploads and sampler state still reach the game's own texture.
TEST(DarwinOpenGL, TextureOverrideIsBoundInPlaceOfTheGameTexture) {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("nightcap-gl-override-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    std::vector<std::uint8_t> level(64);
    for (std::size_t i = 0; i < level.size(); ++i) level[i] = static_cast<std::uint8_t>(i * 3 + 1);
    const graphics::OverrideKey key{graphics::texture::HashBytes(level.data(), level.size()), 4, 4};
    ASSERT_TRUE(graphics::texture::WritePng(dir / graphics::texture::OverrideFileName(key),
                                            graphics::RgbaImage{8, 8, std::vector<std::uint8_t>(8 * 8 * 4, 77)}));
    graphics::TextureOverrideOptions options;
    options.prefetch = false;
    auto overrides = std::make_shared<graphics::TextureOverrides>(dir, std::filesystem::path(), options);
    set_texture_overrides(overrides);
    const loader::HostLibrary library = make_opengl();
    bind_opengl(lookup_textures);
    const auto gl = [&]<typename Fn>(const char* name, Fn*) { return reinterpret_cast<Fn*>(*library.find(name)); };
    const auto active = gl("_glActiveTexture", &fake_active);
    const auto bind = gl("_glBindTexture", &fake_bind);
    const auto storage = gl("_glTexStorage2D", &fake_storage);
    const auto sub = gl("_glTexSubImage2D", &fake_sub);
    const auto parameteri = gl("_glTexParameteri", &fake_parameteri);
    const auto remove = gl("_glDeleteTextures", &fake_delete);
    constexpr unsigned kTexture2d = 0x0de1, kGame = 5, kWrapS = 0x2802, kMinFilter = 0x2801;

    active(0x84c0);
    bind(kTexture2d, kGame);
    storage(kTexture2d, 3, 0x8058, 4, 4);
    parameteri(kTexture2d, kMinFilter, 0x2703);
    sub(kTexture2d, 0, 0, 0, 4, 4, 0x1908, 0x1401, level.data());
    bind(kTexture2d, 0);
    overrides->WaitIdle();

    active(0x84c2);
    bind(kTexture2d, kGame);
    const unsigned shown = g_gl.bound[2];
    ASSERT_NE(shown, kGame);
    const FakeTexture& replacement = g_gl.textures[shown];
    ASSERT_EQ(replacement.levels.size(), 4U);
    EXPECT_EQ(replacement.levels[0], std::make_pair(8, 8));
    EXPECT_EQ(replacement.first_texel, 77);
    EXPECT_EQ(replacement.params.at(0x813d), 3.0F);
    EXPECT_EQ(replacement.params.at(kMinFilter), 0x2703);

    parameteri(kTexture2d, kWrapS, 0x812f);
    sub(kTexture2d, 0, 0, 0, 1, 1, 0x1908, 0x1401, level.data());
    EXPECT_EQ(g_gl.bound[2], shown);
    EXPECT_EQ(g_gl.textures[kGame].params.at(kWrapS), 0x812f);
    EXPECT_EQ(g_gl.textures[shown].params.at(kWrapS), 0x812f);
    EXPECT_EQ(g_gl.textures[kGame].sub_uploads, 2);
    EXPECT_EQ(g_gl.textures[shown].sub_uploads, 0);

    remove(1, &kGame);
    EXPECT_TRUE(g_gl.textures[shown].deleted);
    EXPECT_TRUE(g_gl.textures[kGame].deleted);
    set_texture_overrides(nullptr);
    bind_opengl([](const char*) -> void* { return nullptr; });
    std::filesystem::remove_all(dir);
}
#endif

}  // namespace
}  // namespace nightcap::darwin
