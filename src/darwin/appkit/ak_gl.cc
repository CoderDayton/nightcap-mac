// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// NSOpenGLPixelFormat and NSOpenGLContext over the backend's GL contexts.

#include "ak.h"
#include "nightcap/darwin/opengl.h"
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
#include "graphics/opengl_textures.h"
#endif

namespace nightcap::darwin::ak {

namespace {

constexpr std::int64_t kSwapInterval = 222;
Id g_current = nullptr;

int window_of(Id context) {
    Id view = object_prop(context, "view");
    Id window = view != nullptr ? S(view).window : nullptr;
    return window != nullptr ? S(window).backend_id : 0;
}

// A context without a drawable still answers queries, as on macOS, so it borrows
// a hidden window until its view gets one.
int drawable_of(Id context) {
    if (const int window = window_of(context)) return window;
    static int scratch = 0;
    if (scratch == 0) {
        appkit::WindowSpec spec;
        spec.title = "nightcap-gl";
        spec.width = spec.height = 64;
        spec.surface = appkit::Surface::kOpenGl;
        spec.scratch = true;
        scratch = appkit_backend().create_window(spec);
    }
    return scratch;
}

bool realize(Id context) {
    State& s = S(context);
    if (s.backend_id != 0) return true;
    const int window = drawable_of(context);
    if (window == 0) return false;
    s.backend_id = appkit_backend().create_gl_context(window, 3, 2);
    return s.backend_id != 0;
}

Id format_init(Id self, Sel, const std::uint32_t*) { return self; }
void format_values(Id, Sel, std::int32_t* values, std::int64_t, std::int32_t) {
    if (values != nullptr) *values = 0;
}

Id context_init(Id self, Sel, Id format, Id share) {
    set_object_prop(self, "format", format);
    set_object_prop(self, "share", share);
    return self;
}
void context_set_view(Id self, Sel, Id view) {
    set_object_prop(self, "view", view);
    if (g_current == self) realize(self);
}
Id context_view(Id self, Sel) { return object_prop(self, "view"); }
void context_make_current(Id self, Sel) {
    if (!realize(self)) return;
    g_current = self;
    appkit_backend().make_current(S(self).backend_id, drawable_of(self));
    bind_opengl([](const char* name) { return appkit_backend().gl_proc(name); });
    appkit_backend().set_swap_interval(static_cast<int>(number_prop(self, "swapInterval")));
}
void context_clear_current(Class, Sel) {
    if (g_current != nullptr) appkit_backend().make_current(0, 0);
    g_current = nullptr;
}
Id context_current(Class, Sel) { return g_current; }
void context_flush(Id self, Sel) {
    if (S(self).backend_id != 0) appkit_backend().swap(window_of(self));
#if NIGHTCAP_HAVE_TEXTURE_OVERRIDES
    gl_texture_overrides_new_frame();
#endif
}
void context_update(Id, Sel) {}
void context_set_values(Id self, Sel, const std::int32_t* values, std::int64_t parameter) {
    if (parameter != kSwapInterval || values == nullptr) return;
    set_number_prop(self, "swapInterval", *values);
    if (g_current == self) appkit_backend().set_swap_interval(*values);
}
void context_get_values(Id self, Sel, std::int32_t* values, std::int64_t parameter) {
    if (values != nullptr)
        *values = parameter == kSwapInterval ? static_cast<std::int32_t>(number_prop(self, "swapInterval")) : 0;
}
void context_clear_drawable(Id self, Sel) { set_object_prop(self, "view", nullptr); }
void context_dealloc(Id self, Sel) {
    if (S(self).backend_id != 0) appkit_backend().destroy_gl_context(S(self).backend_id);
    if (g_current == self) g_current = nullptr;
    ak_dealloc(self, nullptr);
}

}  // namespace

void gl_view_changed(Id) {}

void define_gl() {
    Class root = &objc::g_nsobject_class;
    Builder format("NSOpenGLPixelFormat", root);
    format.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .method("initWithAttributes:", format_init)
        .method("getValues:forAttribute:forVirtualScreen:", format_values);
    format.finish();

    Builder context("NSOpenGLContext", root);
    context.ivar("_impl")
        .method("dealloc", context_dealloc)
        .method("initWithFormat:shareContext:", context_init)
        .method("setView:", context_set_view)
        .method("view", context_view)
        .method("makeCurrentContext", context_make_current)
        .method("flushBuffer", context_flush)
        .method("update", context_update)
        .method("setValues:forParameter:", context_set_values)
        .method("getValues:forParameter:", context_get_values)
        .method("clearDrawable", context_clear_drawable)
        .cmethod("clearCurrentContext", context_clear_current)
        .cmethod("currentContext", context_current);
    context.finish();
}

}  // namespace nightcap::darwin::ak
