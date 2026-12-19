// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "opengl_textures.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "nightcap/graphics/texture_override.h"

namespace nightcap::darwin {
namespace {

using GLenum = unsigned;
using GLuint = unsigned;
using GLint = int;
using GLsizei = int;

constexpr GLenum kTexture2d = 0x0de1, kTexture0 = 0x84c0, kRgba = 0x1908, kBgra = 0x80e1, kUnsignedByte = 0x1401;
constexpr GLenum kRgba8 = 0x8058, kSrgb8Alpha8 = 0x8c43, kBaseLevel = 0x813c, kMaxLevel = 0x813d;
constexpr GLenum kPixelUnpackBuffer = 0x88ec, kPixelUnpackBufferBinding = 0x88ef;
// Row length, skip rows, skip pixels, alignment, and the tight value each gets for our uploads.
constexpr std::array<std::pair<GLenum, GLint>, 4> kUnpack{{{0x0cf2, 0}, {0x0cf3, 0}, {0x0cf4, 0}, {0x0cf5, 1}}};
// Magnification and minification filters, wrap S and T, anisotropy.
constexpr std::array<GLenum, 5> kSamplerParams{0x2800, 0x2801, 0x2802, 0x2803, 0x84fe};
constexpr std::size_t kUnits = 192;

std::atomic<std::shared_ptr<graphics::TextureOverrides>> g_overrides;
std::shared_ptr<graphics::TextureOverrides> g_engine;

struct Real {
    void (*active_texture)(GLenum);
    void (*bind_texture)(GLenum, GLuint);
    void (*delete_textures)(GLsizei, const GLuint*);
    void (*gen_textures)(GLsizei, GLuint*);
    void (*tex_storage_2d)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
    void (*tex_image_2d)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*);
    void (*compressed_tex_image_2d)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void*);
    void (*tex_sub_image_2d)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*);
    void (*compressed_tex_sub_image_2d)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLsizei, const void*);
    void (*tex_parameteri)(GLenum, GLenum, GLint);
    void (*tex_parameterf)(GLenum, GLenum, float);
    void (*tex_parameterfv)(GLenum, GLenum, const float*);
    void (*get_tex_parameterfv)(GLenum, GLenum, float*);
    void (*get_integerv)(GLenum, GLint*);
    void (*pixel_storei)(GLenum, GLint);
    void (*bind_buffer)(GLenum, GLuint);
    void (*generate_mipmap)(GLenum);
    void (*copy_tex_sub_image_2d)(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei);
    void (*get_tex_image)(GLenum, GLint, GLenum, GLenum, void*);
} g_real;

std::optional<graphics::TexelLayout> compressed_layout(GLenum format) {
    switch (format) {
    case 0x83f0:
    case 0x83f1:
    case 0x8c4c:
    case 0x8c4d: return graphics::TexelLayout::kBc1;
    case 0x83f2:
    case 0x8c4e: return graphics::TexelLayout::kBc2;
    case 0x83f3:
    case 0x8c4f: return graphics::TexelLayout::kBc3;
    default: return std::nullopt;
    }
}

std::optional<graphics::TexelLayout> plain_layout(GLenum internal, GLenum format, GLenum type) {
    if ((internal != kRgba8 && internal != kSrgb8Alpha8) || type != kUnsignedByte) return std::nullopt;
    if (format == kRgba) return graphics::TexelLayout::kRgba8;
    if (format == kBgra) return graphics::TexelLayout::kBgra8;
    return std::nullopt;
}

bool is_srgb(GLenum format) { return format == kSrgb8Alpha8 || (format >= 0x8c4c && format <= 0x8c4f); }

std::size_t level_bytes(graphics::TexelLayout layout, std::uint32_t width, std::uint32_t height) {
    if (layout == graphics::TexelLayout::kRgba8 || layout == graphics::TexelLayout::kBgra8) {
        return std::size_t{width} * height * 4;
    }
    const std::size_t block = layout == graphics::TexelLayout::kBc1 ? 8 : 16;
    return std::size_t{(width + 3) / 4} * ((height + 3) / 4) * block;
}

// The matcher thread shows and hides; GL work waits for the game's thread.
class Pending final : public graphics::OverrideTarget {
public:
    Result<void> Show(const graphics::Replacement& replacement) override {
        const std::lock_guard guard(lock_);
        want_ = replacement;
        changed_ = true;
        return {};
    }
    void Hide() override {
        const std::lock_guard guard(lock_);
        want_.reset();
        changed_ = true;
    }
    bool Take(std::optional<graphics::Replacement>& out) {
        const std::lock_guard guard(lock_);
        if (!changed_) return false;
        changed_ = false;
        out = std::exchange(want_, std::nullopt);
        return true;
    }

private:
    std::mutex lock_;
    std::optional<graphics::Replacement> want_;
    bool changed_ = false;
};

struct Tracked {
    GLenum format = 0;
    std::uint32_t width = 0, height = 0, levels = 1;
    bool attached = false;
    std::shared_ptr<Pending> target;
    std::unique_ptr<graphics::TextureOverrideSession> session;
    GLuint replacement = 0;
};

std::mutex g_lock;
std::unordered_map<GLuint, Tracked> g_textures;

// What the game bound per unit, and what GL has bound in its place.
struct Binding {
    std::size_t unit = 0;
    std::array<GLuint, kUnits> game{}, actual{};
};
thread_local Binding t_bound;

void drop_replacement(Tracked& texture) {
    if (texture.replacement != 0) g_real.delete_textures(1, &texture.replacement);
    texture.replacement = 0;
}

void build_replacement(Tracked& texture, GLuint name, const graphics::Replacement& replacement) {
    std::array<float, kSamplerParams.size()> sampler{};
    g_real.bind_texture(kTexture2d, name);
    for (std::size_t i = 0; i < sampler.size(); ++i)
        g_real.get_tex_parameterfv(kTexture2d, kSamplerParams[i], &sampler[i]);
    drop_replacement(texture);
    g_real.gen_textures(1, &texture.replacement);
    g_real.bind_texture(kTexture2d, texture.replacement);
    const GLint internal = static_cast<GLint>(is_srgb(texture.format) ? kSrgb8Alpha8 : kRgba8);
    // The game's unpack state is still set; read our pixels tightly from client memory.
    std::array<GLint, kUnpack.size()> unpack{};
    GLint buffer = 0;
    g_real.get_integerv(kPixelUnpackBufferBinding, &buffer);
    for (std::size_t i = 0; i < kUnpack.size(); ++i) {
        g_real.get_integerv(kUnpack[i].first, &unpack[i]);
        g_real.pixel_storei(kUnpack[i].first, kUnpack[i].second);
    }
    if (buffer != 0) g_real.bind_buffer(kPixelUnpackBuffer, 0);
    for (std::size_t level = 0; level < replacement.levels.size(); ++level) {
        const graphics::RgbaImage& image = replacement.levels[level];
        g_real.tex_image_2d(kTexture2d, static_cast<GLint>(level), internal, static_cast<GLsizei>(image.width),
                            static_cast<GLsizei>(image.height), 0, kRgba, kUnsignedByte, image.pixels.data());
    }
    if (buffer != 0) g_real.bind_buffer(kPixelUnpackBuffer, static_cast<GLuint>(buffer));
    for (std::size_t i = 0; i < kUnpack.size(); ++i) g_real.pixel_storei(kUnpack[i].first, unpack[i]);
    g_real.tex_parameteri(kTexture2d, kBaseLevel, 0);
    g_real.tex_parameteri(kTexture2d, kMaxLevel, static_cast<GLint>(replacement.levels.size()) - 1);
    for (std::size_t i = 0; i < sampler.size(); ++i) g_real.tex_parameterf(kTexture2d, kSamplerParams[i], sampler[i]);
}

GLuint replacement_for(GLuint name) {
    const std::lock_guard guard(g_lock);
    const auto found = g_textures.find(name);
    if (found == g_textures.end() || found->second.session == nullptr) return 0;
    Tracked& texture = found->second;
    texture.session->ResolveBeforeUse();
    if (std::optional<graphics::Replacement> next; texture.target->Take(next)) {
        if (next && !next->levels.empty()) {
            build_replacement(texture, name, *next);
        } else {
            drop_replacement(texture);
        }
    }
    return texture.replacement;
}

// Runs `call` on the game's own texture when its replacement is bound in its place.
template <typename Call>
void on_game_texture(GLenum target, Call call) {
    const std::size_t unit = t_bound.unit;
    const bool swapped = target == kTexture2d && t_bound.actual[unit] != t_bound.game[unit];
    if (swapped) g_real.bind_texture(kTexture2d, t_bound.game[unit]);
    call();
    if (swapped) g_real.bind_texture(kTexture2d, t_bound.actual[unit]);
}

// A new size or format starts over; the same one again keeps the mip count and the match.
void created(GLuint name, GLint level, GLenum format, GLsizei width, GLsizei height, GLsizei levels) {
    if (name == 0) return;
    const std::lock_guard guard(g_lock);
    Tracked& texture = g_textures[name];
    if (level > 0) {
        texture.levels = std::max(texture.levels, static_cast<std::uint32_t>(level) + 1);
        return;
    }
    const auto w = static_cast<std::uint32_t>(width), h = static_cast<std::uint32_t>(height);
    if (texture.format == format && texture.width == w && texture.height == h) return;
    // Deleting a bound replacement leaves texture 0 bound; put the game's texture back.
    const bool bound = t_bound.game[t_bound.unit] == name && t_bound.actual[t_bound.unit] != name;
    drop_replacement(texture);
    if (bound) {
        t_bound.actual[t_bound.unit] = name;
        g_real.bind_texture(kTexture2d, name);
    }
    texture = Tracked{};
    texture.format = format;
    texture.width = w;
    texture.height = h;
    texture.levels = static_cast<std::uint32_t>(std::max(levels, 1));
}

void uploaded(GLuint name, GLint level, GLint x, GLint y, GLsizei width, GLsizei height,
              std::optional<graphics::TexelLayout> layout, const void* data) {
    if (name == 0 || !layout || data == nullptr || level != 0 || x != 0 || y != 0) return;
    const std::lock_guard guard(g_lock);
    const auto found = g_textures.find(name);
    if (found == g_textures.end()) return;
    Tracked& texture = found->second;
    if (static_cast<std::uint32_t>(width) != texture.width || static_cast<std::uint32_t>(height) != texture.height) {
        return;
    }
    // With an unpack buffer bound, `data` is an offset into it, not a pointer.
    GLint buffer = 0;
    g_real.get_integerv(kPixelUnpackBufferBinding, &buffer);
    if (buffer != 0) return;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    const std::size_t size = level_bytes(*layout, texture.width, texture.height);
    // The client fills new compressed textures with zeros before the real upload.
    if (std::all_of(bytes, bytes + size, [](std::uint8_t byte) { return byte == 0; })) return;
    if (!texture.attached) {
        texture.attached = true;
        texture.target = std::make_shared<Pending>();
        texture.session = g_engine->Attach({*layout, texture.width, texture.height, texture.levels}, texture.target);
    }
    if (texture.session == nullptr) return;
    auto copy = std::make_shared<const std::vector<std::uint8_t>>(bytes, bytes + size);
    const std::uint8_t* start = copy->data();
    texture.session->LevelZeroUploaded({std::move(copy), start, texture.session->tight_row_bytes()});
}

void hook_active_texture(GLenum unit) {
    t_bound.unit = std::min<std::size_t>(unit - kTexture0, kUnits - 1);
    g_real.active_texture(unit);
}

void hook_bind_texture(GLenum target, GLuint name) {
    if (target != kTexture2d) return g_real.bind_texture(target, name);
    const GLuint shown = name != 0 ? replacement_for(name) : 0;
    t_bound.game[t_bound.unit] = name;
    t_bound.actual[t_bound.unit] = shown != 0 ? shown : name;
    g_real.bind_texture(target, t_bound.actual[t_bound.unit]);
}

void hook_delete_textures(GLsizei count, const GLuint* names) {
    {
        const std::lock_guard guard(g_lock);
        for (GLsizei i = 0; i < count; ++i) {
            const auto found = g_textures.find(names[i]);
            if (found == g_textures.end()) continue;
            drop_replacement(found->second);
            g_textures.erase(found);
        }
    }
    g_real.delete_textures(count, names);
}

void hook_tex_storage_2d(GLenum target, GLsizei levels, GLenum format, GLsizei width, GLsizei height) {
    on_game_texture(target, [&] { g_real.tex_storage_2d(target, levels, format, width, height); });
    if (target == kTexture2d) created(t_bound.game[t_bound.unit], 0, format, width, height, levels);
}

void hook_tex_image_2d(GLenum target, GLint level, GLint internal, GLsizei width, GLsizei height, GLint border,
                       GLenum format, GLenum type, const void* data) {
    on_game_texture(target,
                    [&] { g_real.tex_image_2d(target, level, internal, width, height, border, format, type, data); });
    if (target != kTexture2d) return;
    const GLuint name = t_bound.game[t_bound.unit];
    created(name, level, static_cast<GLenum>(internal), width, height, 1);
    uploaded(name, level, 0, 0, width, height, plain_layout(static_cast<GLenum>(internal), format, type), data);
}

void hook_compressed_tex_image_2d(GLenum target, GLint level, GLenum internal, GLsizei width, GLsizei height,
                                  GLint border, GLsizei size, const void* data) {
    on_game_texture(
        target, [&] { g_real.compressed_tex_image_2d(target, level, internal, width, height, border, size, data); });
    if (target != kTexture2d) return;
    const GLuint name = t_bound.game[t_bound.unit];
    created(name, level, internal, width, height, 1);
    uploaded(name, level, 0, 0, width, height, compressed_layout(internal), data);
}

void hook_tex_sub_image_2d(GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height, GLenum format,
                           GLenum type, const void* data) {
    on_game_texture(target, [&] { g_real.tex_sub_image_2d(target, level, x, y, width, height, format, type, data); });
    if (target != kTexture2d) return;
    const GLuint name = t_bound.game[t_bound.unit];
    GLenum internal = 0;
    {
        const std::lock_guard guard(g_lock);
        if (const auto found = g_textures.find(name); found != g_textures.end()) internal = found->second.format;
    }
    uploaded(name, level, x, y, width, height, plain_layout(internal, format, type), data);
}

void hook_compressed_tex_sub_image_2d(GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height,
                                      GLenum format, GLsizei size, const void* data) {
    on_game_texture(
        target, [&] { g_real.compressed_tex_sub_image_2d(target, level, x, y, width, height, format, size, data); });
    if (target == kTexture2d)
        uploaded(t_bound.game[t_bound.unit], level, x, y, width, height, compressed_layout(format), data);
}

void hook_generate_mipmap(GLenum target) {
    on_game_texture(target, [&] { g_real.generate_mipmap(target); });
}

void hook_copy_tex_sub_image_2d(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y,
                                GLsizei width, GLsizei height) {
    on_game_texture(target,
                    [&] { g_real.copy_tex_sub_image_2d(target, level, xoffset, yoffset, x, y, width, height); });
}

void hook_get_tex_image(GLenum target, GLint level, GLenum format, GLenum type, void* pixels) {
    on_game_texture(target, [&] { g_real.get_tex_image(target, level, format, type, pixels); });
}

// Sampler state reaches both textures, so either one samples as the game set it.
template <typename Call>
void set_parameter(GLenum target, GLenum name, Call call) {
    const std::size_t unit = t_bound.unit;
    if (target == kTexture2d && t_bound.actual[unit] != t_bound.game[unit] && name != kBaseLevel && name != kMaxLevel) {
        call();
    }
    on_game_texture(target, call);
}

void hook_tex_parameteri(GLenum target, GLenum name, GLint value) {
    set_parameter(target, name, [&] { g_real.tex_parameteri(target, name, value); });
}
void hook_tex_parameterf(GLenum target, GLenum name, float value) {
    set_parameter(target, name, [&] { g_real.tex_parameterf(target, name, value); });
}
void hook_tex_parameterfv(GLenum target, GLenum name, const float* value) {
    set_parameter(target, name, [&] { g_real.tex_parameterfv(target, name, value); });
}

struct Hook {
    const char* name;
    void* hook;
};
const Hook kHooks[] = {
    {"glActiveTexture", reinterpret_cast<void*>(&hook_active_texture)},
    {"glBindTexture", reinterpret_cast<void*>(&hook_bind_texture)},
    {"glDeleteTextures", reinterpret_cast<void*>(&hook_delete_textures)},
    {"glTexStorage2D", reinterpret_cast<void*>(&hook_tex_storage_2d)},
    {"glTexImage2D", reinterpret_cast<void*>(&hook_tex_image_2d)},
    {"glCompressedTexImage2D", reinterpret_cast<void*>(&hook_compressed_tex_image_2d)},
    {"glTexSubImage2D", reinterpret_cast<void*>(&hook_tex_sub_image_2d)},
    {"glCompressedTexSubImage2D", reinterpret_cast<void*>(&hook_compressed_tex_sub_image_2d)},
    {"glTexParameteri", reinterpret_cast<void*>(&hook_tex_parameteri)},
    {"glTexParameterf", reinterpret_cast<void*>(&hook_tex_parameterf)},
    {"glTexParameterfv", reinterpret_cast<void*>(&hook_tex_parameterfv)},
    {"glGenerateMipmap", reinterpret_cast<void*>(&hook_generate_mipmap)},
    {"glCopyTexSubImage2D", reinterpret_cast<void*>(&hook_copy_tex_sub_image_2d)},
    {"glGetTexImage", reinterpret_cast<void*>(&hook_get_tex_image)},
};

template <typename Fn>
bool load(Fn& slot, void* (*lookup)(const char*), const char* name) {
    slot = reinterpret_cast<Fn>(lookup(name));
    return slot != nullptr;
}

}

void set_gl_texture_overrides(std::shared_ptr<graphics::TextureOverrides> overrides) {
    g_overrides.store(std::move(overrides), std::memory_order_release);
}

bool load_gl_texture_hooks(void* (*lookup)(const char* name)) {
    // Every makeCurrentContext rebinds; the game thread reads g_engine, so write it only when it changes.
    std::shared_ptr<graphics::TextureOverrides> next = g_overrides.load(std::memory_order_acquire);
    if (next != nullptr && next == g_engine) return true;
    g_engine = std::move(next);
    if (g_engine == nullptr) return false;
    // glTexStorage2D is optional; the client falls back to glTexImage2D without it.
    load(g_real.tex_storage_2d, lookup, "glTexStorage2D");
    const bool ok =
        load(g_real.active_texture, lookup, "glActiveTexture") & load(g_real.bind_texture, lookup, "glBindTexture") &
        load(g_real.delete_textures, lookup, "glDeleteTextures") & load(g_real.gen_textures, lookup, "glGenTextures") &
        load(g_real.tex_image_2d, lookup, "glTexImage2D") &
        load(g_real.compressed_tex_image_2d, lookup, "glCompressedTexImage2D") &
        load(g_real.tex_sub_image_2d, lookup, "glTexSubImage2D") &
        load(g_real.compressed_tex_sub_image_2d, lookup, "glCompressedTexSubImage2D") &
        load(g_real.tex_parameteri, lookup, "glTexParameteri") &
        load(g_real.tex_parameterf, lookup, "glTexParameterf") &
        load(g_real.tex_parameterfv, lookup, "glTexParameterfv") &
        load(g_real.get_tex_parameterfv, lookup, "glGetTexParameterfv") &
        load(g_real.get_integerv, lookup, "glGetIntegerv") & load(g_real.pixel_storei, lookup, "glPixelStorei") &
        load(g_real.bind_buffer, lookup, "glBindBuffer") & load(g_real.generate_mipmap, lookup, "glGenerateMipmap") &
        load(g_real.copy_tex_sub_image_2d, lookup, "glCopyTexSubImage2D") &
        load(g_real.get_tex_image, lookup, "glGetTexImage");
    if (!ok) g_engine.reset();
    return ok;
}

void* gl_texture_hook(const char* name) {
    if (g_engine == nullptr) return nullptr;
    for (const Hook& hook : kHooks) {
        if (std::strcmp(hook.name, name) == 0) {
            return hook.hook == reinterpret_cast<void*>(&hook_tex_storage_2d) && g_real.tex_storage_2d == nullptr
                       ? nullptr
                       : hook.hook;
        }
    }
    return nullptr;
}

void gl_texture_overrides_new_frame() {
    if (g_engine != nullptr) g_engine->NewFrame();
}

}
