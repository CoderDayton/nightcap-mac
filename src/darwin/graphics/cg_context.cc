// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CGContext: bitmap contexts drawn through cairo. Without cairo they keep
// their state and leave the pixels alone.

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#if NIGHTCAP_HAVE_CAIRO
#include <cairo.h>
#endif

#include "graphics/cg.h"
#include "registry.h"

namespace nightcap::darwin::cg {
namespace {

fnd::Class g_context_class;

enum Paint { kFill, kEoFill, kStroke, kFillStroke, kEoFillStroke };

struct GState {
    Affine ctm;
    Rgba fill, stroke;
    Model fill_model = kRgb, fill_base = kUnknown;
    std::shared_ptr<void> fill_pattern;
    Size phase{};
    double alpha = 1, line_width = 1, dash_phase = 0, font_size = 0;
    std::vector<double> dash;
    std::int32_t cap = 0, join = 0, blend = 0, text_mode = 0, interpolation = 0;
    bool antialias = true;
};

struct ContextState {
    Format format;
    std::uint8_t* data = nullptr;
    std::vector<std::uint8_t> own;
    Id space = nullptr;
    std::vector<GState> stack{1};
    struct Layer {
        double alpha;
        std::int32_t blend;
        std::size_t depth;  // stack size inside the layer; restores stop there
    };
    std::vector<Layer> layers;
    PathData path;
    Affine text_matrix;
#if NIGHTCAP_HAVE_CAIRO
    cairo_surface_t* surface = nullptr;
    cairo_t* cr = nullptr;
    bool shadow = false;
#endif
    ~ContextState();
    GState& g() { return stack.back(); }
    const GState& g() const { return stack.back(); }
    Affine flip() const { return {1, 0, 0, -1, 0, static_cast<double>(format.height)}; }
};

[[maybe_unused]] bool invertible(const Affine& t) {
    const double det = t.a * t.d - t.b * t.c;
    return det != 0 && std::isfinite(det) && std::isfinite(t.tx) && std::isfinite(t.ty);
}

ContextState* context_of(Id context) {
    return fnd::is_kind(context, g_context_class) ? fnd::state<ContextState>(context) : nullptr;
}

#if NIGHTCAP_HAVE_CAIRO

ContextState::~ContextState() {
    if (cr != nullptr) cairo_destroy(cr);
    if (surface != nullptr) cairo_surface_destroy(surface);
    if (space != nullptr) objc::release(space);
}

cairo_format_t native_format(const Format& f) {
    const std::uint32_t alpha = f.info & kAlphaMask;
    if (f.bits_per_pixel == 8) return alpha == kAlphaOnly ? CAIRO_FORMAT_A8 : CAIRO_FORMAT_INVALID;
    if (f.bits_per_pixel != 32 || (f.info & kByteOrderMask) != kByteOrder32Little) return CAIRO_FORMAT_INVALID;
    if (alpha == kPremultipliedFirst) return CAIRO_FORMAT_ARGB32;
    return alpha == kNoneSkipFirst ? CAIRO_FORMAT_RGB24 : CAIRO_FORMAT_INVALID;
}

// Formats cairo can't draw into get an ARGB32 copy, written back after each operation.
void open_surface(ContextState& s) {
    const Format& f = s.format;
    const int w = static_cast<int>(f.width), h = static_cast<int>(f.height);
    if (const cairo_format_t native = native_format(f); native != CAIRO_FORMAT_INVALID) {
        s.surface = cairo_image_surface_create_for_data(s.data, native, w, h, static_cast<int>(f.bytes_per_row));
        if (cairo_surface_status(s.surface) != CAIRO_STATUS_SUCCESS) {
            cairo_surface_destroy(s.surface);
            s.surface = nullptr;
        }
    }
    if (s.surface == nullptr) {
        s.shadow = true;
        s.surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    }
    s.cr = cairo_create(s.surface);
}

// The client may write its buffer directly between calls, so a shadow copy is reloaded before each draw.
void load_shadow(ContextState& s) {
    if (s.cr == nullptr || !s.shadow) return;
    cairo_surface_flush(s.surface);
    std::uint8_t* pixels = cairo_image_surface_get_data(s.surface);
    const auto stride = static_cast<std::size_t>(cairo_image_surface_get_stride(s.surface));
    for (std::size_t y = 0; pixels != nullptr && y < s.format.height; ++y) {
        auto* out = reinterpret_cast<std::uint32_t*>(pixels + y * stride);
        const std::uint8_t* in = s.data + y * s.format.bytes_per_row;
        for (std::size_t x = 0; x < s.format.width; ++x) out[x] = read_pixel(in, x, s.format);
    }
    cairo_surface_mark_dirty(s.surface);
}

void writeback(ContextState& s) {
    if (s.cr == nullptr) return;
    cairo_surface_flush(s.surface);
    if (!s.shadow) return;
    const std::uint8_t* pixels = cairo_image_surface_get_data(s.surface);
    const auto stride = static_cast<std::size_t>(cairo_image_surface_get_stride(s.surface));
    for (std::size_t y = 0; pixels != nullptr && y < s.format.height; ++y) {
        const auto* in = reinterpret_cast<const std::uint32_t*>(pixels + y * stride);
        std::uint8_t* out = s.data + y * s.format.bytes_per_row;
        for (std::size_t x = 0; x < s.format.width; ++x) write_pixel(out, x, s.format, in[x]);
    }
}

void set_matrix(cairo_t* cr, const Affine& t) {
    cairo_matrix_t m;
    cairo_matrix_init(&m, t.a, t.b, t.c, t.d, t.tx, t.ty);
    cairo_set_matrix(cr, &m);
}

void emit(cairo_t* cr, const PathData& path, const Affine& map) {
    cairo_new_path(cr);
    Point current{};
    for (const PathElement& e : path.elements) {
        const Point p0 = apply(map, e.points[0]), p1 = apply(map, e.points[1]), p2 = apply(map, e.points[2]);
        switch (e.type) {
        case kMoveTo: cairo_move_to(cr, p0.x, p0.y), current = p0; break;
        case kLineTo: cairo_line_to(cr, p0.x, p0.y), current = p0; break;
        case kQuadTo:
            cairo_curve_to(cr, current.x + 2.0 / 3 * (p0.x - current.x), current.y + 2.0 / 3 * (p0.y - current.y),
                           p1.x + 2.0 / 3 * (p0.x - p1.x), p1.y + 2.0 / 3 * (p0.y - p1.y), p1.x, p1.y);
            current = p1;
            break;
        case kCurveTo: cairo_curve_to(cr, p0.x, p0.y, p1.x, p1.y, p2.x, p2.y), current = p2; break;
        case kClose: cairo_close_path(cr); break;
        }
    }
}

cairo_operator_t blend_operator(std::int32_t mode) {
    static constexpr cairo_operator_t kModes[] = {CAIRO_OPERATOR_OVER,        CAIRO_OPERATOR_MULTIPLY,
                                                  CAIRO_OPERATOR_SCREEN,      CAIRO_OPERATOR_OVERLAY,
                                                  CAIRO_OPERATOR_DARKEN,      CAIRO_OPERATOR_LIGHTEN,
                                                  CAIRO_OPERATOR_COLOR_DODGE, CAIRO_OPERATOR_COLOR_BURN,
                                                  CAIRO_OPERATOR_SOFT_LIGHT,  CAIRO_OPERATOR_HARD_LIGHT,
                                                  CAIRO_OPERATOR_DIFFERENCE,  CAIRO_OPERATOR_EXCLUSION,
                                                  CAIRO_OPERATOR_HSL_HUE,     CAIRO_OPERATOR_HSL_SATURATION,
                                                  CAIRO_OPERATOR_HSL_COLOR,   CAIRO_OPERATOR_HSL_LUMINOSITY,
                                                  CAIRO_OPERATOR_CLEAR,       CAIRO_OPERATOR_SOURCE,
                                                  CAIRO_OPERATOR_IN,          CAIRO_OPERATOR_OUT,
                                                  CAIRO_OPERATOR_ATOP,        CAIRO_OPERATOR_DEST_OVER,
                                                  CAIRO_OPERATOR_DEST_IN,     CAIRO_OPERATOR_DEST_OUT,
                                                  CAIRO_OPERATOR_DEST_ATOP,   CAIRO_OPERATOR_XOR,
                                                  CAIRO_OPERATOR_OVER,        CAIRO_OPERATOR_ADD};
    return mode >= 0 && mode < static_cast<std::int32_t>(std::size(kModes)) ? kModes[mode] : CAIRO_OPERATOR_OVER;
}

// The operators with which cairo also clears what a shape leaves uncovered; CG touches only the shape.
bool unbounded(cairo_operator_t op) {
    return op == CAIRO_OPERATOR_IN || op == CAIRO_OPERATOR_OUT || op == CAIRO_OPERATOR_DEST_IN ||
           op == CAIRO_OPERATOR_DEST_ATOP;
}

void apply_style(ContextState& s) {
    const GState& g = s.g();
    cairo_set_operator(s.cr, blend_operator(g.blend));
    cairo_set_antialias(s.cr, g.antialias ? CAIRO_ANTIALIAS_DEFAULT : CAIRO_ANTIALIAS_NONE);
    cairo_set_line_width(s.cr, g.line_width);
    cairo_set_line_cap(s.cr, static_cast<cairo_line_cap_t>(std::clamp(g.cap, 0, 2)));
    cairo_set_line_join(s.cr, static_cast<cairo_line_join_t>(std::clamp(g.join, 0, 2)));
    double total = 0;
    bool valid = true;
    for (double length : g.dash) total += length, valid = valid && length >= 0 && std::isfinite(length);
    if (valid && total > 0) {
        cairo_set_dash(s.cr, g.dash.data(), static_cast<int>(g.dash.size()), g.dash_phase);
    } else {
        cairo_set_dash(s.cr, nullptr, 0, 0);
    }
}

void set_rgba(cairo_t* cr, const Rgba& c, double alpha) { cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a * alpha); }

// Strokes the current path with an unbounded operator. A stroke can't be a clip, so its coverage mixes the blended
// picture into the old one.
void stroke_within(cairo_t* cr, cairo_surface_t* target, const Rgba& color, double alpha) {
    const cairo_operator_t op = cairo_get_operator(cr);
    cairo_push_group_with_content(cr, CAIRO_CONTENT_ALPHA);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_source_rgba(cr, 0, 0, 0, 1);
    cairo_stroke(cr);
    cairo_pattern_t* const coverage = cairo_pop_group(cr);

    cairo_push_group(cr);
    cairo_save(cr);
    cairo_identity_matrix(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, target, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_set_operator(cr, op);
    set_rgba(cr, color, alpha);
    cairo_paint(cr);
    cairo_pattern_t* const blended = cairo_pop_group(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_DEST_OUT);
    cairo_set_source_rgba(cr, 0, 0, 0, 1);
    cairo_mask(cr, coverage);
    cairo_set_operator(cr, CAIRO_OPERATOR_ADD);
    cairo_set_source(cr, blended);
    cairo_mask(cr, coverage);
    cairo_pattern_destroy(blended);
    cairo_pattern_destroy(coverage);
}

void paint_path(ContextState& s, const PathData& device, Paint paint, const Rgba* fill_override) {
    if (s.cr == nullptr || device.empty() || !invertible(s.g().ctm)) return;
    const GState& g = s.g();
    const Affine user = concat(g.ctm, s.flip()), to_user = invert(g.ctm);
    load_shadow(s);
    cairo_save(s.cr);
    apply_style(s);
    if (paint != kStroke) {
        cairo_set_fill_rule(
            s.cr, paint == kEoFill || paint == kEoFillStroke ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING);
        auto* pattern = static_cast<cairo_pattern_t*>(g.fill_pattern.get());
        if (pattern != nullptr && fill_override == nullptr) {
            cairo_identity_matrix(s.cr);
            cairo_set_source(s.cr, pattern);
            set_matrix(s.cr, user);
            emit(s.cr, device, to_user);
            cairo_save(s.cr);
            cairo_clip(s.cr);
            cairo_paint_with_alpha(s.cr, g.alpha);
            cairo_restore(s.cr);
        } else {
            set_matrix(s.cr, user);
            emit(s.cr, device, to_user);
            set_rgba(s.cr, fill_override != nullptr ? *fill_override : g.fill, g.alpha);
            if (unbounded(cairo_get_operator(s.cr))) {
                cairo_save(s.cr);
                cairo_clip(s.cr);
                cairo_paint(s.cr);
                cairo_restore(s.cr);
            } else {
                cairo_fill_preserve(s.cr);
            }
        }
    }
    if (paint == kStroke || paint == kFillStroke || paint == kEoFillStroke) {
        set_matrix(s.cr, user);
        emit(s.cr, device, to_user);
        if (unbounded(cairo_get_operator(s.cr))) {
            stroke_within(s.cr, s.surface, g.stroke, g.alpha);
        } else {
            set_rgba(s.cr, g.stroke, g.alpha);
            cairo_stroke(s.cr);
        }
    }
    cairo_restore(s.cr);
    writeback(s);
}

void clip_path(ContextState& s, const PathData& device, bool even_odd) {
    if (s.cr == nullptr) return;
    set_matrix(s.cr, s.flip());
    emit(s.cr, device, {});
    cairo_set_fill_rule(s.cr, even_odd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING);
    if (device.empty()) cairo_rectangle(s.cr, 0, 0, 0, 0);
    cairo_clip(s.cr);
}

void draw_pixels(ContextState& s, Rect rect, const Pixels& pixels) {
    if (s.cr == nullptr || pixels.width == 0 || pixels.height == 0 || !invertible(s.g().ctm)) return;
    rect = standardize(rect);
    const Affine place{
        rect.size.width / static_cast<double>(pixels.width),
        0,
        0,
        -rect.size.height / static_cast<double>(pixels.height),
        rect.origin.x,
        rect.origin.y + rect.size.height};
    const Affine full = concat(place, concat(s.g().ctm, s.flip()));
    if (!invertible(full)) return;
    cairo_surface_t* image = cairo_image_surface_create_for_data(
        reinterpret_cast<unsigned char*>(const_cast<std::uint32_t*>(pixels.argb.data())), CAIRO_FORMAT_ARGB32,
        static_cast<int>(pixels.width), static_cast<int>(pixels.height), static_cast<int>(pixels.width * 4));
    const GState& g = s.g();
    load_shadow(s);
    cairo_save(s.cr);
    apply_style(s);
    set_matrix(s.cr, full);
    cairo_pattern_t* source = cairo_pattern_create_for_surface(image);
    cairo_pattern_set_filter(source, g.interpolation == 1 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
    cairo_rectangle(s.cr, 0, 0, static_cast<double>(pixels.width), static_cast<double>(pixels.height));
    cairo_clip(s.cr);
    if (pixels.mask) {
        set_rgba(s.cr, g.fill, g.alpha);
        cairo_mask(s.cr, source);
    } else {
        cairo_set_source(s.cr, source);
        cairo_paint_with_alpha(s.cr, g.alpha);
    }
    cairo_pattern_destroy(source);
    cairo_restore(s.cr);
    cairo_surface_destroy(image);
    writeback(s);
}

Id new_context(void* data, std::size_t width, std::size_t height, std::size_t bpc, std::size_t bpr, Id space,
               std::uint32_t info);

// One cell drawn by the client at whole-pixel size, tiled through a cairo pattern.
void set_pattern(ContextState& s, const PatternCell& cell, const double* components) {
    s.g().fill_pattern.reset();
    if (s.cr == nullptr) return;
    const double step_x = std::abs(cell.x_step), step_y = std::abs(cell.y_step);
    if (!(step_x > 0) || !(step_y > 0)) return;
    const std::size_t w = static_cast<std::size_t>(std::clamp(std::ceil(step_x), 1.0, 2048.0));
    const std::size_t h = static_cast<std::size_t>(std::clamp(std::ceil(step_y), 1.0, 2048.0));
    Id cell_context =
        new_context(nullptr, w, h, 8, w * 4, device_rgb_space(), kPremultipliedFirst | kByteOrder32Little);
    if (cell_context == nullptr) return;
    ContextState& cs = *context_of(cell_context);
    cs.g().ctm = {static_cast<double>(w) / step_x, 0, 0, static_cast<double>(h) / step_y, 0, 0};
    if (!cell.colored && components != nullptr) {
        const Rgba tint =
            s.g().fill_base == kUnknown ? Rgba{0, 0, 0, components[0]} : to_rgba(s.g().fill_base, components);
        cs.g().fill = cs.g().stroke = tint;
    }
    cell.draw(cell.info, cell_context);
    writeback(cs);
    const double sx = step_x / static_cast<double>(w), sy = step_y / static_cast<double>(h);
    const Affine to_pattern{sx, 0, 0, -sy, 0, static_cast<double>(h) * sy};
    const Affine phase{1, 0, 0, 1, s.g().phase.width, s.g().phase.height};
    const Affine to_device = concat(concat(to_pattern, cell.matrix), concat(phase, s.flip()));
    if (invertible(to_device)) {
        // The cell's surface borrows its context's buffer, which goes with the context below.
        cairo_surface_t* tile =
            cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(w), static_cast<int>(h));
        cairo_t* copy = cairo_create(tile);
        cairo_set_operator(copy, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_surface(copy, cs.surface, 0, 0);
        cairo_paint(copy);
        cairo_destroy(copy);
        cairo_pattern_t* pattern = cairo_pattern_create_for_surface(tile);
        cairo_surface_destroy(tile);
        cairo_pattern_set_extend(pattern, CAIRO_EXTEND_REPEAT);
        const Affine inverse = invert(to_device);
        cairo_matrix_t m;
        cairo_matrix_init(&m, inverse.a, inverse.b, inverse.c, inverse.d, inverse.tx, inverse.ty);
        cairo_pattern_set_matrix(pattern, &m);
        s.g().fill_pattern =
            std::shared_ptr<void>(pattern, [](void* p) { cairo_pattern_destroy(static_cast<cairo_pattern_t*>(p)); });
    }
    objc::release(cell_context);
}

void save(ContextState& s) {
    if (s.cr != nullptr) cairo_save(s.cr);
}
void restore(ContextState& s) {
    if (s.cr != nullptr) cairo_restore(s.cr);
}
void push_layer(ContextState& s) {
    if (s.cr != nullptr) cairo_push_group(s.cr);
}
void pop_layer(ContextState& s, double alpha, std::int32_t blend) {
    if (s.cr == nullptr) return;
    cairo_pop_group_to_source(s.cr);
    load_shadow(s);
    cairo_save(s.cr);
    cairo_set_operator(s.cr, blend_operator(blend));
    cairo_paint_with_alpha(s.cr, alpha);
    cairo_restore(s.cr);
    writeback(s);
}

#else

ContextState::~ContextState() {
    if (space != nullptr) objc::release(space);
}
void open_surface(ContextState&) {}
void writeback(ContextState&) {}
void paint_path(ContextState&, const PathData&, Paint, const Rgba*) {}
void clip_path(ContextState&, const PathData&, bool) {}
void draw_pixels(ContextState&, Rect, const Pixels&) {}
void set_pattern(ContextState& s, const PatternCell&, const double*) { s.g().fill_pattern.reset(); }
void save(ContextState&) {}
void restore(ContextState&) {}
void push_layer(ContextState&) {}
void pop_layer(ContextState&, double, std::int32_t) {}

#endif

void ensure_class() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_context_class = fnd::Builder("CGContext", &objc::g_nsobject_class)
                              .ivar("_impl")
                              .method("dealloc", dealloc_state<ContextState>)
                              .method("_cfTypeID", type_id<kContextTypeId>)
                              .finish();
    });
}

Id new_context(void* data, std::size_t width, std::size_t height, std::size_t bpc, std::size_t bpr, Id space,
               std::uint32_t info) {
    Format f{width, height, bpc, 0, bpr, info, space_model(space)};
    const std::size_t components = (info & kAlphaMask) == kAlphaOnly ? 0 : model_components(f.model);
    const bool has_alpha = (info & kAlphaMask) != kAlphaNone;
    f.bits_per_pixel = bpc * (components + (has_alpha ? 1 : 0));
    if (f.bits_per_pixel == 24 && has_alpha) f.bits_per_pixel = 32;
    if (f.bytes_per_row == 0) f.bytes_per_row = ((width * f.bits_per_pixel + 7) / 8 + 3) & ~std::size_t{3};
    if (height == 0 || !format_supported(f)) return nullptr;
    ensure_class();
    auto* state = new ContextState;
    state->format = f;
    if (data != nullptr) {
        state->data = static_cast<std::uint8_t*>(data);
    } else {
        state->own.assign(f.bytes_per_row * height, 0);
        state->data = state->own.data();
    }
    state->space = space != nullptr ? objc::retain(space) : nullptr;
    open_surface(*state);
    Id self = fnd::make_instance(g_context_class);
    fnd::state_slot(self) = state;
    return self;
}

template <typename F>
void with(Id context, F&& body) {
    if (ContextState* s = context_of(context)) body(*s);
}

PathData user_rect(const ContextState& s, Rect r) {
    PathData path;
    path.rect(standardize(r));
    path.transform(s.g().ctm);
    return path;
}

Id context_space(Id context) {
    const ContextState* s = context_of(context);
    return s != nullptr ? s->space : nullptr;
}
Id context_retain(Id context) { return context != nullptr ? objc::retain(context) : nullptr; }
void context_release(Id context) {
    if (context != nullptr) objc::release(context);
}

void save_gstate(Id c) {
    with(c, [](ContextState& s) {
        s.stack.push_back(s.g());
        save(s);
    });
}
void restore_gstate(Id c) {
    with(c, [](ContextState& s) {
        // Restoring past an open layer would unbalance cairo's group and put it in an error state.
        if (s.stack.size() <= (s.layers.empty() ? 1 : s.layers.back().depth)) return;
        s.stack.pop_back();
        restore(s);
    });
}
void begin_layer_rect(Id c, Rect, Id) {
    with(c, [](ContextState& s) {
        const double alpha = s.g().alpha;
        const std::int32_t blend = s.g().blend;
        s.stack.push_back(s.g());
        s.layers.push_back({alpha, blend, s.stack.size()});
        s.g().alpha = 1, s.g().blend = 0;
        push_layer(s);
    });
}
void end_layer(Id c) {
    with(c, [](ContextState& s) {
        if (s.layers.empty()) return;
        const ContextState::Layer layer = s.layers.back();
        while (s.stack.size() > layer.depth) {
            s.stack.pop_back();
            restore(s);
        }
        s.layers.pop_back();
        s.stack.pop_back();
        pop_layer(s, layer.alpha, layer.blend);
    });
}

Affine get_ctm(Id c) {
    const ContextState* s = context_of(c);
    return s != nullptr ? s->stack.back().ctm : Affine{};
}
void concat_ctm(Id c, Affine t) {
    with(c, [&](ContextState& s) { s.g().ctm = concat(t, s.g().ctm); });
}
void scale_ctm(Id c, double sx, double sy) { concat_ctm(c, {sx, 0, 0, sy, 0, 0}); }
void translate_ctm(Id c, double tx, double ty) { concat_ctm(c, {1, 0, 0, 1, tx, ty}); }
void rotate_ctm(Id c, double angle) {
    const double cs = std::cos(angle), sn = std::sin(angle);
    concat_ctm(c, {cs, sn, -sn, cs, 0, 0});
}

void begin_path(Id c) {
    with(c, [](ContextState& s) { s.path = {}; });
}
void add_rect(Id c, Rect r) {
    with(c, [&](ContextState& s) {
        const PathData piece = user_rect(s, r);
        s.path.elements.insert(s.path.elements.end(), piece.elements.begin(), piece.elements.end());
        s.path.start = s.path.current = piece.start;
    });
}
void add_path(Id c, Id path) {
    with(c, [&](ContextState& s) {
        const PathData* source = path_data(path);
        if (source == nullptr || source->empty()) return;
        PathData piece = *source;
        piece.transform(s.g().ctm);
        s.path.elements.insert(s.path.elements.end(), piece.elements.begin(), piece.elements.end());
        s.path.start = piece.start, s.path.current = piece.current;
    });
}

void consume(Id c, Paint paint) {
    with(c, [&](ContextState& s) {
        const PathData path = std::exchange(s.path, {});
        paint_path(s, path, paint, nullptr);
    });
}
void fill_path(Id c) { consume(c, kFill); }
void eo_fill_path(Id c) { consume(c, kEoFill); }
void stroke_path(Id c) { consume(c, kStroke); }
void fill_rect(Id c, Rect r) {
    with(c, [&](ContextState& s) { paint_path(s, user_rect(s, r), kFill, nullptr); });
}
void clip(Id c) {
    with(c, [](ContextState& s) { clip_path(s, std::exchange(s.path, {}), false); });
}
void eo_clip(Id c) {
    with(c, [](ContextState& s) { clip_path(s, std::exchange(s.path, {}), true); });
}
void clip_to_rect(Id c, Rect r) {
    with(c, [&](ContextState& s) { clip_path(s, user_rect(s, r), false); });
}
void clip_to_rects(Id c, const Rect* rects, std::size_t count) {
    with(c, [&](ContextState& s) {
        PathData all;
        for (std::size_t i = 0; rects != nullptr && i < count; ++i) {
            const PathData piece = user_rect(s, rects[i]);
            all.elements.insert(all.elements.end(), piece.elements.begin(), piece.elements.end());
        }
        clip_path(s, all, false);
    });
}

void draw_image(Id c, Rect rect, Id image) {
    const Pixels* pixels = image_pixels(image);
    if (pixels == nullptr) return;
    with(c, [&](ContextState& s) { draw_pixels(s, rect, *pixels); });
}
void draw_shading(Id, Id) {}

void set_fill_color(Id c, Id color) {
    with(c, [&](ContextState& s) {
        Rgba rgba;
        if (!color_rgba(color, rgba)) return;
        s.g().fill = rgba, s.g().fill_model = kRgb;
        s.g().fill_pattern.reset();
    });
}
void set_stroke_color(Id c, Id color) {
    with(c, [&](ContextState& s) {
        if (Rgba rgba; color_rgba(color, rgba)) s.g().stroke = rgba;
    });
}
void set_rgb_fill(Id c, double r, double g, double b, double a) {
    with(c, [&](ContextState& s) {
        s.g().fill = to_rgba(kRgb, std::array<double, 4>{r, g, b, a}.data());
        s.g().fill_model = kRgb;
        s.g().fill_pattern.reset();
    });
}
void set_gray_fill(Id c, double gray, double a) {
    with(c, [&](ContextState& s) {
        s.g().fill = to_rgba(kMonochrome, std::array<double, 2>{gray, a}.data());
        s.g().fill_model = kRgb;
        s.g().fill_pattern.reset();
    });
}
void set_fill_space(Id c, Id space) {
    with(c, [&](ContextState& s) {
        s.g().fill_model = space_model(space);
        s.g().fill_base = space_base_model(space);
        s.g().fill = {0, 0, 0, 1};
        s.g().fill_pattern.reset();
    });
}
void set_fill_pattern(Id c, Id pattern, const double* components) {
    const PatternCell* cell = pattern_cell(pattern);
    with(c, [&](ContextState& s) {
        if (cell != nullptr) set_pattern(s, *cell, components);
    });
}
void set_pattern_phase(Id c, Size phase) {
    with(c, [&](ContextState& s) { s.g().phase = phase; });
}

void set_alpha(Id c, double alpha) {
    with(c, [&](ContextState& s) { s.g().alpha = std::clamp(alpha, 0.0, 1.0); });
}
void set_blend(Id c, std::int32_t mode) {
    with(c, [&](ContextState& s) { s.g().blend = mode; });
}
void set_line_width(Id c, double width) {
    with(c, [&](ContextState& s) { s.g().line_width = std::max(width, 0.0); });
}
void set_line_cap(Id c, std::int32_t cap) {
    with(c, [&](ContextState& s) { s.g().cap = cap; });
}
void set_line_join(Id c, std::int32_t join) {
    with(c, [&](ContextState& s) { s.g().join = join; });
}
void set_line_dash(Id c, double phase, const double* lengths, std::size_t count) {
    with(c, [&](ContextState& s) {
        s.g().dash_phase = phase;
        s.g().dash.assign(lengths, lengths != nullptr ? lengths + count : lengths);
    });
}
void set_antialias(Id c, bool on) {
    with(c, [&](ContextState& s) { s.g().antialias = on; });
}
void set_smooth_fonts(Id, bool) {}
void set_interpolation(Id c, std::int32_t quality) {
    with(c, [&](ContextState& s) { s.g().interpolation = quality; });
}
void set_font_size(Id c, double size) {
    with(c, [&](ContextState& s) { s.g().font_size = size; });
}
void set_text_mode(Id c, std::int32_t mode) {
    with(c, [&](ContextState& s) { s.g().text_mode = mode; });
}
Affine get_text_matrix(Id c) {
    const ContextState* s = context_of(c);
    return s != nullptr ? s->text_matrix : Affine{};
}
void set_text_matrix(Id c, Affine t) {
    with(c, [&](ContextState& s) { s.text_matrix = t; });
}
void set_text_position(Id c, double x, double y) {
    with(c, [&](ContextState& s) { s.text_matrix.tx = x, s.text_matrix.ty = y; });
}
void synchronize(Id c) {
    with(c, [](ContextState& s) { writeback(s); });
}

}  // namespace

bool is_context(Id context) { return context_of(context) != nullptr; }
Affine text_matrix(Id context) { return get_text_matrix(context); }
Affine device_matrix(Id context) { return get_ctm(context); }

void draw_text_path(Id context, const PathData& path, const Rgba* color) {
    with(context, [&](ContextState& s) {
        PathData device = path;
        device.transform(s.g().ctm);
        switch (s.g().text_mode & 3) {
        case 0: return paint_path(s, device, kFill, color);
        case 1: return paint_path(s, device, kStroke, color);
        case 2: return paint_path(s, device, kFillStroke, color);
        default: return;
        }
    });
}

void fill_shape(Id context, PathData shape, const Rgba& color) {
    with(context, [&](ContextState& s) {
        shape.transform(s.g().ctm);
        paint_path(s, shape, kFill, &color);
    });
}

void define_contexts(loader::HostLibrary& library) {
    ensure_class();
    define(library, "_CGBitmapContextCreate", &new_context);
    define(library, "_CGBitmapContextGetColorSpace", &context_space);
    define(library, "_CGContextRetain", &context_retain);
    define(library, "_CGContextRelease", &context_release);
    define(library, "_CGContextSaveGState", &save_gstate);
    define(library, "_CGContextRestoreGState", &restore_gstate);
    define(library, "_CGContextBeginTransparencyLayerWithRect", &begin_layer_rect);
    define(library, "_CGContextEndTransparencyLayer", &end_layer);
    define(library, "_CGContextGetCTM", &get_ctm);
    define(library, "_CGContextConcatCTM", &concat_ctm);
    define(library, "_CGContextScaleCTM", &scale_ctm);
    define(library, "_CGContextTranslateCTM", &translate_ctm);
    define(library, "_CGContextRotateCTM", &rotate_ctm);
    define(library, "_CGContextBeginPath", &begin_path);
    define(library, "_CGContextAddRect", &add_rect);
    define(library, "_CGContextAddPath", &add_path);
    define(library, "_CGContextFillPath", &fill_path);
    define(library, "_CGContextEOFillPath", &eo_fill_path);
    define(library, "_CGContextStrokePath", &stroke_path);
    define(library, "_CGContextFillRect", &fill_rect);
    define(library, "_CGContextClip", &clip);
    define(library, "_CGContextEOClip", &eo_clip);
    define(library, "_CGContextClipToRect", &clip_to_rect);
    define(library, "_CGContextClipToRects", &clip_to_rects);
    define(library, "_CGContextDrawImage", &draw_image);
    define(library, "_CGContextDrawShading", &draw_shading);
    define(library, "_CGContextSetFillColorWithColor", &set_fill_color);
    define(library, "_CGContextSetStrokeColorWithColor", &set_stroke_color);
    define(library, "_CGContextSetRGBFillColor", &set_rgb_fill);
    define(library, "_CGContextSetGrayFillColor", &set_gray_fill);
    define(library, "_CGContextSetFillColorSpace", &set_fill_space);
    define(library, "_CGContextSetFillPattern", &set_fill_pattern);
    define(library, "_CGContextSetPatternPhase", &set_pattern_phase);
    define(library, "_CGContextSetAlpha", &set_alpha);
    define(library, "_CGContextSetBlendMode", &set_blend);
    define(library, "_CGContextSetLineWidth", &set_line_width);
    define(library, "_CGContextSetLineCap", &set_line_cap);
    define(library, "_CGContextSetLineJoin", &set_line_join);
    define(library, "_CGContextSetLineDash", &set_line_dash);
    define(library, "_CGContextSetShouldAntialias", &set_antialias);
    define(library, "_CGContextSetShouldSmoothFonts", &set_smooth_fonts);
    define(library, "_CGContextSetInterpolationQuality", &set_interpolation);
    define(library, "_CGContextSetFontSize", &set_font_size);
    define(library, "_CGContextSetTextDrawingMode", &set_text_mode);
    define(library, "_CGContextGetTextMatrix", &get_text_matrix);
    define(library, "_CGContextSetTextMatrix", &set_text_matrix);
    define(library, "_CGContextSetTextPosition", &set_text_position);
    define(library, "_CGContextSynchronize", &synchronize);
    define(library, "_CGContextFlush", &synchronize);
}

}  // namespace nightcap::darwin::cg
