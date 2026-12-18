// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#include "window/gl_upscaler.h"
#include <SDL3/SDL.h>
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nightcap::window {
namespace {
#define GL_UPS_FNS(X) X(glGetIntegerv) X(glGetBooleanv) X(glIsEnabled) X(glEnable) X(glDisable) X(glViewport) X(glScissor) X(glColorMask) X(glUseProgram) X(glBindVertexArray) X(glGenVertexArrays) X(glActiveTexture) X(glBindTexture) X(glGenTextures) X(glDeleteTextures) X(glTexImage2D) X(glTexParameteri) X(glBindFramebuffer) X(glGenFramebuffers) X(glDeleteFramebuffers) X(glFramebufferTexture2D) X(glCheckFramebufferStatus) X(glBindRenderbuffer) X(glGenRenderbuffers) X(glDeleteRenderbuffers) X(glRenderbufferStorage) X(glFramebufferRenderbuffer) X(glDrawArrays) X(glUniform4f) X(glUniform1f) X(glUniform1i) X(glGetUniformLocation) X(glCreateShader) X(glShaderSource) X(glCompileShader) X(glGetShaderiv) X(glGetShaderInfoLog) X(glDeleteShader) X(glCreateProgram) X(glAttachShader) X(glLinkProgram) X(glGetProgramiv)
struct Gl {
#define DEC(n) decltype(&::n) n = nullptr;
    GL_UPS_FNS(DEC)
#undef DEC
    bool Load() noexcept {
        bool ok = true;
#define LD(n) ok = (n = reinterpret_cast<decltype(&::n)>(SDL_GL_GetProcAddress(#n))) != nullptr && ok;
        GL_UPS_FNS(LD)
#undef LD
        return ok;
    }
};
constexpr const char* kVs = "#version 400\nout vec2 v_uv;\nvoid main(){vec2 c=vec2((gl_VertexID<<1)&2,gl_VertexID&2);v_uv=c;gl_Position=vec4(c*2.0-1.0,0.0,1.0);}\n";
constexpr const char* kFs = R"(#version 400
uniform sampler2D u_source;
uniform vec4 u_viewport_info; // xy = 1/in_size, zw = in_size
uniform float u_sharpness;
in vec2 v_uv;
out vec4 frag_color;

float fastLanczos2(float x) {
  float wA = x - 4.0;
  float wB = x * wA - wA;
  wA *= wA;
  return wB * wA;
}

vec2 weightY(float dx, float dy, float c, float std_dev) {
  float x = (dx * dx + dy * dy) * 0.55 + clamp(abs(c) * std_dev, 0.0, 1.0);
  float w = fastLanczos2(x);
  return vec2(w, w * c);
}

void main() {
  // Align to texel centers so textureGather samples the exact 2x2 footprint
  vec2 img_coord = v_uv * u_viewport_info.zw - 0.5;
  vec2 base_pixel = floor(img_coord);
  vec2 pl = img_coord - base_pixel;
  vec2 gather_uv = (base_pixel + 0.5) * u_viewport_info.xy;

  // Gather green channel (luma proxy) for 2x2 block: w=(0,0), z=(1,0), x=(0,1), y=(1,1)
  vec4 c00 = textureGather(u_source, gather_uv, 1);
  vec4 c10 = textureGather(u_source, gather_uv + vec2(u_viewport_info.x, 0.0), 1);
  vec4 c01 = textureGather(u_source, gather_uv + vec2(0.0, u_viewport_info.y), 1);

  float min_g = min(min(c00.x, c00.y), min(c00.z, c00.w));
  float max_g = max(max(c00.x, c00.y), max(c00.z, c00.w));
  float contrast = max_g - min_g;
  float std_dev = 2.18 / max(contrast, 1e-4);

  // Bilinear reference luma at subpixel offset pl
  float top_g = mix(c00.w, c00.z, pl.x);
  float bot_g = mix(c00.x, c00.y, pl.x);
  float ref_g = mix(top_g, bot_g, pl.y);

  vec2 aWY = vec2(0.0);
  aWY += weightY(pl.x,       pl.y,       c00.w - ref_g, std_dev);
  aWY += weightY(pl.x - 1.0, pl.y,       c00.z - ref_g, std_dev);
  aWY += weightY(pl.x,       pl.y - 1.0, c00.x - ref_g, std_dev);
  aWY += weightY(pl.x - 1.0, pl.y - 1.0, c00.y - ref_g, std_dev);
  aWY += weightY(pl.x - 2.0, pl.y,       c10.z - ref_g, std_dev);
  aWY += weightY(pl.x - 2.0, pl.y - 1.0, c10.y - ref_g, std_dev);
  aWY += weightY(pl.x,       pl.y - 2.0, c01.x - ref_g, std_dev);
  aWY += weightY(pl.x - 1.0, pl.y - 2.0, c01.y - ref_g, std_dev);

  vec4 base = texture(u_source, v_uv);
  float target_g = clamp(ref_g + (aWY.y / max(aWY.x, 1e-4)), min_g, max_g);
  float delta = (target_g - ref_g) * u_sharpness;
  frag_color = vec4(clamp(base.rgb + vec3(delta), 0.0, 1.0), base.a);
})";
struct State {
    SDL_GLContext ctx = nullptr; bool failed = false; Gl gl;
    GLuint prog = 0, vao = 0, fbo = 0, tex = 0, rb = 0;
    GLint u_src = -1, u_vp = -1, u_sharp = -1; int nw = 0, nh = 0, sw = 0, sh = 0;
    GLuint Comp(GLenum t, const char* s) noexcept {
        GLuint shd = gl.glCreateShader(t); gl.glShaderSource(shd, 1, &s, nullptr); gl.glCompileShader(shd);
        GLint ok = 0; gl.glGetShaderiv(shd, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512] = {}; gl.glGetShaderInfoLog(shd, 511, nullptr, log);
            std::fprintf(stderr, "  [upscale] SGSR1 compile fail: %s\n", log);
            gl.glDeleteShader(shd); return 0;
        }
        return shd;
    }
    bool Ready(SDL_GLContext c) noexcept {
        if (c == ctx) return !failed;
        *this = State{}; ctx = c;
        if (!gl.Load()) return !(failed = true);
        GLuint vs = Comp(GL_VERTEX_SHADER, kVs), fs = Comp(GL_FRAGMENT_SHADER, kFs);
        if (!vs || !fs) return !(failed = true);
        prog = gl.glCreateProgram(); gl.glAttachShader(prog, vs); gl.glAttachShader(prog, fs); gl.glLinkProgram(prog);
        gl.glDeleteShader(vs); gl.glDeleteShader(fs);
        GLint ok = 0; gl.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) return !(failed = true);
        u_src = gl.glGetUniformLocation(prog, "u_source"); u_vp = gl.glGetUniformLocation(prog, "u_viewport_info"); u_sharp = gl.glGetUniformLocation(prog, "u_sharpness");
        gl.glGenVertexArrays(1, &vao); return true;
    }
    bool Ensure(int w, int h) noexcept {
        int tw = 0, th = 0; ScaleGlExtent(w, h, tw, th);
        if (fbo && w == nw && h == nh && tw == sw && th == sh) return true;
        GLint dfb = 0, rfb = 0, ptex = 0, prb = 0;
        gl.glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfb); gl.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfb);
        gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &ptex); gl.glGetIntegerv(GL_RENDERBUFFER_BINDING, &prb);
        if (fbo) gl.glDeleteFramebuffers(1, &fbo);
        if (tex) gl.glDeleteTextures(1, &tex);
        if (rb) gl.glDeleteRenderbuffers(1, &rb);
        nw = w; nh = h; sw = tw; sh = th;
        gl.glGenTextures(1, &tex); gl.glBindTexture(GL_TEXTURE_2D, tex);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sw, sh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glGenRenderbuffers(1, &rb); gl.glBindRenderbuffer(GL_RENDERBUFFER, rb);
        gl.glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, sw, sh);
        gl.glGenFramebuffers(1, &fbo); gl.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
        bool ok = gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        gl.glBindTexture(GL_TEXTURE_2D, GLuint(ptex)); gl.glBindRenderbuffer(GL_RENDERBUFFER, GLuint(prb));
        gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(dfb)); gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(rfb));
        return ok ? true : !(failed = true);
    }
};
State& GetState() noexcept { static State s; return s; }
std::atomic<int> g_win_w{0};
std::atomic<int> g_win_h{0};
}  // namespace
int GlRenderScalePercent() noexcept {
    static const int s = []() noexcept { const char* e = std::getenv("NIGHTCAP_RENDER_SCALE"); return (!e || !*e) ? 67 : std::clamp(std::atoi(e), 50, 100); }();
    return s;
}
bool GlUpscalerEnabled() noexcept {
    static const bool on = []() noexcept { const char* e = std::getenv("NIGHTCAP_UPSCALER"); return e && !std::strcmp(e, "sgsr1") && GlRenderScalePercent() < 100; }();
    return on;
}
void ScaleGlExtent(int nw, int nh, int& sw, int& sh) noexcept {
    const int s = GlRenderScalePercent();
    sw = std::max(1, static_cast<int>(std::lround(double(nw) * s / 100.0)));
    sh = std::max(1, static_cast<int>(std::lround(double(nh) * s / 100.0)));
}
void UpdateGlWindowSize(SDL_Window* win) noexcept {
    if (!win) return;
    int w = 0, h = 0;
    if (SDL_GetWindowSizeInPixels(win, &w, &h) && w > 0 && h > 0) {
        g_win_w.store(w, std::memory_order_relaxed);
        g_win_h.store(h, std::memory_order_relaxed);
    }
}
unsigned EnsureGlUpscaleTarget() noexcept {
    if (!GlUpscalerEnabled()) return 0;
    SDL_GLContext ctx = SDL_GL_GetCurrentContext();
    int w = g_win_w.load(std::memory_order_relaxed);
    int h = g_win_h.load(std::memory_order_relaxed);
    if (!ctx || w <= 0 || h <= 0) return 0;
    State& st = GetState(); return (st.Ready(ctx) && st.Ensure(w, h)) ? st.fbo : 0;
}
void UpscaleGlFrame(SDL_Window* win) noexcept {
    if (!GlUpscalerEnabled() || !win) return;
    UpdateGlWindowSize(win);
    SDL_GLContext ctx = SDL_GL_GetCurrentContext();
    int w = g_win_w.load(std::memory_order_relaxed);
    int h = g_win_h.load(std::memory_order_relaxed);
    if (!ctx || w <= 0 || h <= 0) return;
    State& st = GetState(); if (!st.Ready(ctx) || !st.fbo) return;
    GLint p = 0, vao = 0, act = 0, tex = 0, dfb = 0, rfb = 0, vp[4] = {};
    GLboolean mask[4] = {}, blend = st.gl.glIsEnabled(GL_BLEND), sc = st.gl.glIsEnabled(GL_SCISSOR_TEST), dp = st.gl.glIsEnabled(GL_DEPTH_TEST), cull = st.gl.glIsEnabled(GL_CULL_FACE);
    st.gl.glGetIntegerv(GL_CURRENT_PROGRAM, &p); st.gl.glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    st.gl.glGetIntegerv(GL_ACTIVE_TEXTURE, &act); st.gl.glActiveTexture(GL_TEXTURE0); st.gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
    st.gl.glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfb); st.gl.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfb);
    st.gl.glGetIntegerv(GL_VIEWPORT, vp); st.gl.glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    st.gl.glDisable(GL_BLEND); st.gl.glDisable(GL_SCISSOR_TEST); st.gl.glDisable(GL_DEPTH_TEST); st.gl.glDisable(GL_CULL_FACE);
    st.gl.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    st.gl.glBindFramebuffer(GL_FRAMEBUFFER, 0); st.gl.glViewport(0, 0, w, h);
    st.gl.glUseProgram(st.prog); st.gl.glBindVertexArray(st.vao);
    st.gl.glActiveTexture(GL_TEXTURE0); st.gl.glBindTexture(GL_TEXTURE_2D, st.tex);
    st.gl.glUniform1i(st.u_src, 0); st.gl.glUniform4f(st.u_vp, 1.0f / float(st.sw), 1.0f / float(st.sh), float(st.sw), float(st.sh));
    static const float sharp = []() noexcept { const char* e = std::getenv("NIGHTCAP_SHARPNESS"); int v = (!e || !*e) ? 80 : std::clamp(std::atoi(e), 0, 100); return float(v) / 100.0f; }();
    st.gl.glUniform1f(st.u_sharp, sharp);
    st.gl.glDrawArrays(GL_TRIANGLES, 0, 3);
    if (blend) st.gl.glEnable(GL_BLEND); if (sc) st.gl.glEnable(GL_SCISSOR_TEST); if (dp) st.gl.glEnable(GL_DEPTH_TEST); if (cull) st.gl.glEnable(GL_CULL_FACE);
    st.gl.glColorMask(mask[0], mask[1], mask[2], mask[3]); st.gl.glViewport(vp[0], vp[1], vp[2], vp[3]);
    st.gl.glActiveTexture(GL_TEXTURE0); st.gl.glBindTexture(GL_TEXTURE_2D, GLuint(tex)); st.gl.glActiveTexture(GLenum(act));
    st.gl.glBindVertexArray(GLuint(vao)); st.gl.glUseProgram(GLuint(p));
    st.gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(dfb)); st.gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(rfb));
}
}  // namespace nightcap::window
