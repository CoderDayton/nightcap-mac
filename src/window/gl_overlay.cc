// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/gl_overlay.h"

#include <SDL3/SDL.h>
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "nightcap/graphics/overlay_source.h"

namespace nightcap::window {
namespace {

using graphics::kMaxOverlayLayers;

#define NIGHTCAP_GL_OVERLAY_FUNCTIONS(X)                                                                             \
    X(glGetIntegerv)                                                                                                 \
    X(glGetBooleanv)                                                                                                 \
    X(glIsEnabled)                                                                                                   \
    X(glEnable)                                                                                                      \
    X(glDisable)                                                                                                     \
    X(glBlendFuncSeparate)                                                                                           \
    X(glBlendEquationSeparate) X(glViewport) X(glScissor) X(glColorMask) X(glUseProgram) X(glBindVertexArray)        \
        X(glGenVertexArrays) X(glActiveTexture) X(glBindTexture) X(glGenTextures) X(glTexImage2D) X(glTexSubImage2D) \
            X(glTexParameteri) X(glPixelStorei) X(glBindFramebuffer) X(glBindBuffer) X(glDrawArrays) X(glUniform1f)  \
                X(glUniform1i) X(glUniform2i) X(glGetUniformLocation) X(glCreateShader) X(glShaderSource)            \
                    X(glCompileShader) X(glDeleteShader) X(glCreateProgram) X(glAttachShader) X(glLinkProgram)       \
                        X(glGetProgramiv)

struct Gl {
#define NIGHTCAP_DECLARE(name) decltype(&::name) name = nullptr;
    NIGHTCAP_GL_OVERLAY_FUNCTIONS(NIGHTCAP_DECLARE)
#undef NIGHTCAP_DECLARE

    bool Load() {
        bool ok = true;
#define NIGHTCAP_LOAD(name) \
    ok = (name = reinterpret_cast<decltype(&::name)>(SDL_GL_GetProcAddress(#name))) != nullptr && ok;
        NIGHTCAP_GL_OVERLAY_FUNCTIONS(NIGHTCAP_LOAD)
#undef NIGHTCAP_LOAD
        return ok;
    }
};

constexpr const char* kVertex = R"(#version 150
void main() {
  vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
})";

// GL rows count from the bottom; the overlay's from the top.
constexpr const char* kFragment = R"(#version 150
uniform sampler2D overlay;
uniform ivec2 origin;
uniform ivec2 last;
uniform int view_height;
uniform float opacity;
out vec4 color;
void main() {
  color = texelFetch(overlay, min(ivec2(int(gl_FragCoord.x), view_height - 1 - int(gl_FragCoord.y)) - origin, last), 0);
  color.a *= opacity;
})";

// Capabilities the overlay sets, and the value it draws with.
constexpr std::array<std::pair<GLenum, bool>, 7> kCaps{{
    {GL_BLEND, true},
    {GL_SCISSOR_TEST, true},
    {GL_DEPTH_TEST, false},
    {GL_STENCIL_TEST, false},
    {GL_CULL_FACE, false},
    {GL_FRAMEBUFFER_SRGB, false},
    {GL_RASTERIZER_DISCARD, false},
}};

constexpr std::array<GLenum, 5> kUnpack{
    GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS,
    GL_PIXEL_UNPACK_BUFFER_BINDING};

struct Saved {
    GLint program = 0, vertex_array = 0, active = 0, texture = 0, framebuffer = 0;
    GLint viewport[4] = {}, scissor[4] = {};
    GLint src_rgb = 0, dst_rgb = 0, src_alpha = 0, dst_alpha = 0, eq_rgb = 0, eq_alpha = 0;
    GLboolean mask[4] = {};
    std::array<GLboolean, kCaps.size()> caps{};
    std::array<GLint, kUnpack.size()> unpack{};
};

// GL objects belong to one context; a new context starts over.
struct Compositor {
    SDL_GLContext context = nullptr;
    bool failed = false;
    Gl gl;
    GLuint program = 0, vertex_array = 0;
    GLint origin = -1, last = -1, view_height = -1, opacity = -1;
    std::array<GLuint, kMaxOverlayLayers> textures{};
    std::array<graphics::LayerTexture, kMaxOverlayLayers> have{};

    bool Ready(SDL_GLContext current) {
        if (current == context) return !failed;
        *this = Compositor{};
        context = current;
        failed = !Setup();
        if (failed) std::fprintf(stderr, "  [window] OpenGL overlay unavailable\n");
        return !failed;
    }

    bool Setup() {
        if (!gl.Load()) return false;
        const GLuint vertex = Compile(GL_VERTEX_SHADER, kVertex);
        const GLuint fragment = Compile(GL_FRAGMENT_SHADER, kFragment);
        program = gl.glCreateProgram();
        gl.glAttachShader(program, vertex);
        gl.glAttachShader(program, fragment);
        gl.glLinkProgram(program);
        gl.glDeleteShader(vertex);
        gl.glDeleteShader(fragment);
        GLint linked = GL_FALSE;
        gl.glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE) return false;
        origin = gl.glGetUniformLocation(program, "origin");
        last = gl.glGetUniformLocation(program, "last");
        view_height = gl.glGetUniformLocation(program, "view_height");
        opacity = gl.glGetUniformLocation(program, "opacity");
        gl.glGenVertexArrays(1, &vertex_array);
        gl.glGenTextures(static_cast<GLsizei>(textures.size()), textures.data());
        return true;
    }

    GLuint Compile(GLenum stage, const char* source) {
        const GLuint shader = gl.glCreateShader(stage);
        gl.glShaderSource(shader, 1, &source, nullptr);
        gl.glCompileShader(shader);
        return shader;
    }

    Saved Save() {
        Saved s;
        gl.glGetIntegerv(GL_CURRENT_PROGRAM, &s.program);
        gl.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s.vertex_array);
        gl.glGetIntegerv(GL_ACTIVE_TEXTURE, &s.active);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.texture);
        gl.glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s.framebuffer);
        gl.glGetIntegerv(GL_VIEWPORT, s.viewport);
        gl.glGetIntegerv(GL_SCISSOR_BOX, s.scissor);
        gl.glGetIntegerv(GL_BLEND_SRC_RGB, &s.src_rgb);
        gl.glGetIntegerv(GL_BLEND_DST_RGB, &s.dst_rgb);
        gl.glGetIntegerv(GL_BLEND_SRC_ALPHA, &s.src_alpha);
        gl.glGetIntegerv(GL_BLEND_DST_ALPHA, &s.dst_alpha);
        gl.glGetIntegerv(GL_BLEND_EQUATION_RGB, &s.eq_rgb);
        gl.glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &s.eq_alpha);
        gl.glGetBooleanv(GL_COLOR_WRITEMASK, s.mask);
        for (std::size_t i = 0; i < kCaps.size(); ++i) s.caps[i] = gl.glIsEnabled(kCaps[i].first);
        for (std::size_t i = 0; i < kUnpack.size(); ++i) gl.glGetIntegerv(kUnpack[i], &s.unpack[i]);
        return s;
    }

    void Restore(const Saved& s) {
        for (std::size_t i = 0; i < kCaps.size(); ++i) {
            s.caps[i] != GL_FALSE ? gl.glEnable(kCaps[i].first) : gl.glDisable(kCaps[i].first);
        }
        for (std::size_t i = 0; i + 1 < kUnpack.size(); ++i) gl.glPixelStorei(kUnpack[i], s.unpack[i]);
        gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(s.unpack.back()));
        gl.glColorMask(s.mask[0], s.mask[1], s.mask[2], s.mask[3]);
        gl.glBlendEquationSeparate(static_cast<GLenum>(s.eq_rgb), static_cast<GLenum>(s.eq_alpha));
        gl.glBlendFuncSeparate(static_cast<GLenum>(s.src_rgb), static_cast<GLenum>(s.dst_rgb),
                               static_cast<GLenum>(s.src_alpha), static_cast<GLenum>(s.dst_alpha));
        gl.glScissor(s.scissor[0], s.scissor[1], s.scissor[2], s.scissor[3]);
        gl.glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
        gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(s.framebuffer));
        gl.glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(s.texture));
        gl.glActiveTexture(static_cast<GLenum>(s.active));
        gl.glBindVertexArray(static_cast<GLuint>(s.vertex_array));
        gl.glUseProgram(static_cast<GLuint>(s.program));
    }

    void Upload(std::size_t index, const graphics::OverlayBitmap& bitmap) {
        graphics::LayerTexture& texture = have[index];
        const graphics::LayerAction action = graphics::PlanLayer(texture, bitmap, GL_RGBA8);
        if (action == graphics::LayerAction::kKeep) return;
        gl.glBindTexture(GL_TEXTURE_2D, textures[index]);
        if (action == graphics::LayerAction::kRecreate) {
            const graphics::LayerExtent extent = graphics::GrownExtent(bitmap.width, bitmap.height);
            gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(extent.width),
                            static_cast<GLsizei>(extent.height), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            texture = {0, extent.width, extent.height, GL_RGBA8};
        }
        gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(bitmap.width),
                           static_cast<GLsizei>(bitmap.height), GL_RGBA, GL_UNSIGNED_BYTE, bitmap.rgba.data());
        texture.id = bitmap.id;
    }
};

}

void DrawGlOverlay(SDL_Window* window) {
    if (!graphics::HasOverlaySource()) return;
    int width = 0, height = 0;
    if (!SDL_GetWindowSizeInPixels(window, &width, &height) || width <= 0 || height <= 0) return;
    const std::shared_ptr<graphics::OverlaySource> source = graphics::CurrentOverlaySource();
    if (source == nullptr) return;
    const float scale = SDL_GetWindowDisplayScale(window);
    source->NoteView(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                     scale > 0.0F && std::isfinite(scale) ? scale : 1.0F);
    const std::shared_ptr<const graphics::OverlayFrame> frame = source->Frame();
    if (frame == nullptr) return;
    std::array<std::pair<std::size_t, graphics::LayerClip>, kMaxOverlayLayers> visible{};
    std::size_t shown = 0;
    for (std::size_t i = 0; i < std::min(frame->count, kMaxOverlayLayers); ++i) {
        if (const std::optional<graphics::LayerClip> clip = graphics::ClipLayer(
                frame->layers[i], static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))) {
            visible[shown++] = {i, *clip};
        }
    }
    static Compositor compositor;
    if (shown == 0 || !compositor.Ready(SDL_GL_GetCurrentContext())) return;
    Gl& gl = compositor.gl;
    const Saved saved = compositor.Save();
    for (const auto& [cap, on] : kCaps) on ? gl.glEnable(cap) : gl.glDisable(cap);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    gl.glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    gl.glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    gl.glViewport(0, 0, width, height);
    gl.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    gl.glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl.glUseProgram(compositor.program);
    gl.glBindVertexArray(compositor.vertex_array);
    gl.glUniform1i(compositor.view_height, height);
    for (const auto& [index, clip] : std::span(visible).first(shown)) {
        const graphics::OverlayLayer& layer = frame->layers[index];
        compositor.Upload(index, *layer.bitmap);
        gl.glBindTexture(GL_TEXTURE_2D, compositor.textures[index]);
        for (std::size_t i = 0; i < graphics::DrawCount(layer); ++i) {
            const std::optional<graphics::LayerDraw> draw = graphics::DrawAt(layer, clip, i);
            if (!draw) continue;
            const auto high = static_cast<GLsizei>(draw->clip.height);
            gl.glScissor(draw->clip.left, height - draw->clip.top - high, static_cast<GLsizei>(draw->clip.width), high);
            gl.glUniform2i(compositor.origin, draw->origin_x, draw->origin_y);
            gl.glUniform2i(compositor.last, draw->last_x, draw->last_y);
            gl.glUniform1f(compositor.opacity, std::clamp(draw->opacity, 0.0F, 1.0F));
            gl.glDrawArrays(GL_TRIANGLES, 0, 3);
        }
    }
    compositor.Restore(saved);
}

}
