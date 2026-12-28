// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CTTypesetter, CTLine and CTRun, and glyph outlines drawn into CG contexts.
// Lines lay glyphs out from the cmap and advances, left to right, with no
// shaping; characters the font lacks come from its fontconfig fallbacks.

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "coretext/text.h"
#include "graphics/cg.h"
#include "nightcap/darwin/coregraphics.h"
#include "registry.h"

namespace nightcap::darwin::text {
namespace {

using cg::Affine;
using cg::Point;
using fnd::Id;

constexpr unsigned long kRunTypeId = 4002, kLineTypeId = 4004, kTypesetterTypeId = 4005;
constexpr std::size_t kMaxFallbackFaces = 48;

struct Range {
    long location, length;
};
struct NSRange {
    unsigned long location, length;
};

fnd::Class g_run_class, g_line_class, g_typesetter_class;

struct RunState {
    Id font = nullptr, attributes = nullptr;
    std::vector<std::uint16_t> glyphs;
    std::vector<Point> positions;
    std::vector<double> advances;
    std::vector<long> indices;
    Range range{};
    ~RunState() {
        if (font != nullptr) objc::release(font);
        if (attributes != nullptr) objc::release(attributes);
    }
};
struct LineState {
    std::vector<Id> runs;
    Id run_array = nullptr;
    double width = 0, trailing = 0;
    ~LineState() {
        if (run_array != nullptr) objc::release(run_array);
        for (Id run : runs) objc::release(run);
    }
};
struct TypesetterState {
    Id string = nullptr;
    ~TypesetterState() {
        if (string != nullptr) objc::release(string);
    }
};

void ensure_classes() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_run_class = fnd::Builder("CTRun", &objc::g_nsobject_class)
                          .ivar("_impl")
                          .method("dealloc", cg::dealloc_state<RunState>)
                          .method("_cfTypeID", cg::type_id<kRunTypeId>)
                          .finish();
        g_line_class = fnd::Builder("CTLine", &objc::g_nsobject_class)
                           .ivar("_impl")
                           .method("dealloc", cg::dealloc_state<LineState>)
                           .method("_cfTypeID", cg::type_id<kLineTypeId>)
                           .finish();
        g_typesetter_class = fnd::Builder("CTTypesetter", &objc::g_nsobject_class)
                                 .ivar("_impl")
                                 .method("dealloc", cg::dealloc_state<TypesetterState>)
                                 .method("_cfTypeID", cg::type_id<kTypesetterTypeId>)
                                 .finish();
    });
}

RunState* run_of(Id run) { return fnd::is_kind(run, g_run_class) ? fnd::state<RunState>(run) : nullptr; }
LineState* line_of(Id line) { return fnd::is_kind(line, g_line_class) ? fnd::state<LineState>(line) : nullptr; }

Affine glyph_space(const FontParts& font) {
    const double s = font.size / font.face->metrics().units_per_em;
    const double* m = font.matrix;
    return cg::concat({s, 0, 0, s, 0, 0}, {m[0], m[1], m[2], m[3], m[4], m[5]});
}

void append_glyph(cg::PathData& out, const Face& face, std::uint32_t glyph, const Affine& t) {
    for (const OutlineSegment& seg : face.outline(glyph)) {
        const auto at = [&](int i) { return cg::apply(t, {seg.x[i], seg.y[i]}); };
        switch (seg.kind) {
        case OutlineSegment::kMove: out.move(at(0)); break;
        case OutlineSegment::kLine: out.line(at(0)); break;
        case OutlineSegment::kQuad: out.quad(at(0), at(1)); break;
        case OutlineSegment::kCubic: out.curve(at(0), at(1), at(2)); break;
        case OutlineSegment::kClose: out.close(); break;
        }
    }
}

// Fallback faces per primary family, opened as characters need them.
struct Fallbacks {
    std::vector<FaceInfo> infos;
    std::vector<FaceRef> opened;
    std::map<char32_t, int> chosen;
};
std::mutex g_fallback_lock;

FaceRef fallback_for(const FaceRef& primary, char32_t code) {
    static std::map<std::string, Fallbacks> chains;
    std::lock_guard lock(g_fallback_lock);
    const std::string& family = primary->info().family;
    auto [it, fresh] = chains.try_emplace(family);
    Fallbacks& chain = it->second;
    if (fresh) chain.infos = fallbacks(family);
    if (const auto found = chain.chosen.find(code); found != chain.chosen.end()) {
        return found->second >= 0 ? chain.opened[static_cast<std::size_t>(found->second)] : nullptr;
    }
    for (std::size_t i = 0; i < std::min(chain.infos.size(), kMaxFallbackFaces); ++i) {
        if (i == chain.opened.size()) chain.opened.push_back(open_face(chain.infos[i]));
        if (chain.opened[i] != nullptr && chain.opened[i]->glyph_for(code) != 0) {
            chain.chosen[code] = static_cast<int>(i);
            return chain.opened[i];
        }
    }
    chain.chosen[code] = -1;
    return nullptr;
}

bool is_space(char16_t c) { return c == u' ' || c == u'\t' || c == u'\n' || c == u'\r' || c == 0xa0 || c == 0x3000; }

Id font_key() { return fnd::constant_string("NSFont"); }
Id color_key() { return fnd::constant_string("CTForegroundColor"); }
Id kern_key() { return fnd::constant_string("NSKern"); }

struct Builder {
    LineState& line;
    const std::u16string& text;
    double x = 0;

    void add_run(Id font, const FontParts& parts, Id attributes, long start, long end, double kern) {
        auto* run = new RunState;
        run->font = objc::retain(font);
        if (attributes == nullptr) {
            run->attributes = fnd::new_dictionary_from({{font_key(), font}});
        } else if (fnd::msg<Id>(attributes, "objectForKey:", font_key()) == font) {
            run->attributes = objc::retain(attributes);
        } else {
            run->attributes = fnd::msg<Id>(attributes, "mutableCopy");
            fnd::msg<void>(run->attributes, "setObject:forKey:", font, font_key());
        }
        run->range = {start, end - start};
        const Affine space = glyph_space(parts);
        for (long i = start; i < end; ++i) {
            char32_t code = text[static_cast<std::size_t>(i)];
            const bool pair = code >= 0xd800 && code < 0xdc00 && i + 1 < end &&
                              text[static_cast<std::size_t>(i) + 1] >= 0xdc00 &&
                              text[static_cast<std::size_t>(i) + 1] < 0xe000;
            if (pair) code = 0x10000 + ((code - 0xd800) << 10) + (text[static_cast<std::size_t>(i) + 1] - 0xdc00);
            std::uint32_t glyph = parts.face->glyph_for(code);
            // Few fonts have a tab or an ideographic space, and the missing glyph draws a box.
            if (glyph == 0 && code < 0x10000 && is_space(static_cast<char16_t>(code)))
                glyph = parts.face->glyph_for(U' ');
            const double advance =
                cg::apply(space, {static_cast<double>(parts.face->advance(glyph)), 0}).x - space.tx + kern;
            run->glyphs.push_back(static_cast<std::uint16_t>(glyph));
            run->positions.push_back({x, 0});
            run->advances.push_back(advance);
            run->indices.push_back(i);
            x += advance;
            if (pair) ++i;
        }
        Id self = fnd::make_instance(g_run_class);
        fnd::state_slot(self) = run;
        line.runs.push_back(self);
    }

    // One attribute run, split where characters fall back to another face.
    void add_span(Id attributes, long start, long end) {
        // Per span: a fallback font carries this span's size and matrix.
        std::map<Face*, Id> fonts;
        Id font = fnd::msg<Id>(attributes, "objectForKey:", font_key());
        FontParts parts{};
        Id owned_default = nullptr;
        if (!font_parts(font, parts)) {
            owned_default = new_default_font();
            font = owned_default;
            if (!font_parts(font, parts)) {
                if (owned_default != nullptr) objc::release(owned_default);
                return;
            }
        }
        const Id kern_number = fnd::msg<Id>(attributes, "objectForKey:", kern_key());
        const double kern = kern_number != nullptr ? fnd::msg<double>(kern_number, "doubleValue") : 0;
        const auto face_for = [&](long i) -> FaceRef {
            const char16_t c = text[static_cast<std::size_t>(i)];
            if (c >= 0xdc00 && c < 0xe000) return nullptr;
            char32_t code = c;
            if (c >= 0xd800 && c < 0xdc00 && i + 1 < end) {
                code = 0x10000 + ((code - 0xd800) << 10) + (text[static_cast<std::size_t>(i) + 1] - 0xdc00);
            }
            if (is_space(c) || parts.face->glyph_for(code) != 0) return parts.face;
            FaceRef other = fallback_for(parts.face, code);
            return other != nullptr ? other : parts.face;
        };
        long piece = start;
        FaceRef current = face_for(start);
        if (current == nullptr) current = parts.face;
        for (long i = start + 1; i <= end; ++i) {
            FaceRef next = i < end ? face_for(i) : nullptr;
            if (i < end && (next == nullptr || next == current)) continue;
            if (current == parts.face) {
                add_run(font, parts, attributes, piece, i, kern);
            } else {
                Id& other = fonts[current.get()];
                FontParts swapped = parts;
                swapped.face = current;
                if (other == nullptr) other = new_font_with(swapped);
                add_run(other, swapped, attributes, piece, i, kern);
            }
            piece = i, current = next;
        }
        for (auto& [face, other] : fonts) objc::release(other);
        if (owned_default != nullptr) objc::release(owned_default);
    }
};

Id new_line(Id attributed, Range range) {
    if (attributed == nullptr) return nullptr;
    ensure_classes();
    const std::u16string text = fnd::utf16_of(fnd::msg<Id>(attributed, "string"));
    const long total = static_cast<long>(text.size());
    long start = std::clamp(range.location, 0L, total);
    const long end = range.length > 0 ? std::min(total, start + range.length) : total;
    auto* line = new LineState;
    Builder builder{*line, text};
    for (long at = start; at < end;) {
        NSRange effective{};
        Id attributes =
            fnd::msg<Id>(attributed, "attributesAtIndex:effectiveRange:", static_cast<unsigned long>(at), &effective);
        long span_end = std::min(end, static_cast<long>(effective.location + effective.length));
        if (span_end <= at) span_end = end;
        builder.add_span(attributes, at, span_end);
        at = span_end;
    }
    line->width = builder.x;
    for (auto run = line->runs.rbegin(); run != line->runs.rend(); ++run) {
        const RunState& r = *run_of(*run);
        bool stop = false;
        for (std::size_t i = r.glyphs.size(); i-- > 0;) {
            if (!is_space(text[static_cast<std::size_t>(r.indices[i])])) {
                stop = true;
                break;
            }
            line->trailing += r.advances[i];
        }
        if (stop) break;
    }
    Id self = fnd::make_instance(g_line_class);
    fnd::state_slot(self) = line;
    return self;
}

Id typesetter_create(Id attributed, Id) {
    if (attributed == nullptr) return nullptr;
    ensure_classes();
    Id self = fnd::make_instance(g_typesetter_class);
    fnd::state_slot(self) = new TypesetterState{fnd::msg<Id>(attributed, "copy")};
    return self;
}
Id typesetter_create_line(Id typesetter, Range range) {
    if (!fnd::is_kind(typesetter, g_typesetter_class)) return nullptr;
    return new_line(fnd::state<TypesetterState>(typesetter)->string, range);
}
Id line_create(Id attributed) { return new_line(attributed, {0, 0}); }

Id line_glyph_runs(Id line) {
    LineState* state = line_of(line);
    if (state == nullptr) return nullptr;
    if (state->run_array == nullptr) state->run_array = fnd::new_array(state->runs);
    return state->run_array;
}
double line_trailing_whitespace(Id line) {
    const LineState* state = line_of(line);
    return state != nullptr ? state->trailing : 0;
}

void draw_run(const RunState& run, Id context, const Affine& text_matrix) {
    FontParts parts{};
    if (!font_parts(run.font, parts)) return;
    const Affine space = glyph_space(parts);
    cg::PathData path;
    for (std::size_t i = 0; i < run.glyphs.size(); ++i) {
        const Affine place{1, 0, 0, 1, run.positions[i].x, run.positions[i].y};
        append_glyph(path, *parts.face, run.glyphs[i], cg::concat(cg::concat(space, place), text_matrix));
    }
    cg::Rgba color;
    const bool colored = cg::color_rgba(fnd::msg<Id>(run.attributes, "objectForKey:", color_key()), color);
    cg::draw_text_path(context, path, colored ? &color : nullptr);
}

void line_draw(Id line, Id context) {
    const LineState* state = line_of(line);
    if (state == nullptr || !cg::is_context(context)) return;
    const Affine text_matrix = cg::text_matrix(context);
    for (Id run : state->runs) draw_run(*run_of(run), context, text_matrix);
}

// User-space distance up to the next whole device pixel. Qt's glyph cache passes baselines up to a pixel low, by an
// amount that depends on the glyph's height.
double baseline_rise(const Affine& glyph, const Affine& device) {
    if (!host_displays() || glyph.b != 0 || device.b != 0 || device.c != 0 || device.d == 0) return 0;
    const double y = glyph.ty * device.d + device.ty;
    return (std::ceil(y - 1e-6) - y) / device.d;
}

void font_draw_glyphs(Id font, const std::uint16_t* glyphs, const Point* positions, std::size_t count, Id context) {
    FontParts parts{};
    if (glyphs == nullptr || positions == nullptr || !cg::is_context(context) || !font_parts(font, parts)) return;
    const Affine space = glyph_space(parts), text_matrix = cg::text_matrix(context);
    const Affine device = cg::device_matrix(context);
    cg::PathData path;
    for (std::size_t i = 0; i < count; ++i) {
        const Affine place{1, 0, 0, 1, positions[i].x, positions[i].y};
        Affine glyph = cg::concat(cg::concat(space, place), text_matrix);
        glyph.ty += baseline_rise(glyph, device);
        append_glyph(path, *parts.face, glyphs[i], glyph);
    }
    cg::draw_text_path(context, path, nullptr);
}

Id font_create_path_for_glyph(Id font, std::uint16_t glyph, const Affine* matrix) {
    FontParts parts{};
    if (!font_parts(font, parts)) return nullptr;
    const Affine space = glyph_space(parts);
    cg::PathData path;
    append_glyph(path, *parts.face, glyph, matrix != nullptr ? cg::concat(space, *matrix) : space);
    return cg::new_path(std::move(path));
}

// CFRange arguments: a zero length means through the end of the run.
template <typename T>
void copy_range(const std::vector<T>& source, Range range, T* out) {
    if (out == nullptr) return;
    const long size = static_cast<long>(source.size());
    const long start = std::clamp(range.location, 0L, size);
    const long end = range.length > 0 ? std::min(size, start + range.length) : size;
    std::copy(source.begin() + start, source.begin() + end, out);
}

long run_glyph_count(Id run) {
    const RunState* r = run_of(run);
    return r != nullptr ? static_cast<long>(r->glyphs.size()) : 0;
}
void run_glyphs(Id run, Range range, std::uint16_t* out) {
    if (const RunState* r = run_of(run)) copy_range(r->glyphs, range, out);
}
const std::uint16_t* run_glyphs_ptr(Id run) {
    const RunState* r = run_of(run);
    return r != nullptr && !r->glyphs.empty() ? r->glyphs.data() : nullptr;
}
void run_positions(Id run, Range range, Point* out) {
    if (const RunState* r = run_of(run)) copy_range(r->positions, range, out);
}
const Point* run_positions_ptr(Id run) {
    const RunState* r = run_of(run);
    return r != nullptr && !r->positions.empty() ? r->positions.data() : nullptr;
}
void run_indices(Id run, Range range, long* out) {
    if (const RunState* r = run_of(run)) copy_range(r->indices, range, out);
}
const long* run_indices_ptr(Id run) {
    const RunState* r = run_of(run);
    return r != nullptr && !r->indices.empty() ? r->indices.data() : nullptr;
}
Range run_string_range(Id run) {
    const RunState* r = run_of(run);
    return r != nullptr ? r->range : Range{};
}
std::uint32_t run_status(Id) { return 0; }
Id run_attributes(Id run) {
    const RunState* r = run_of(run);
    return r != nullptr ? r->attributes : nullptr;
}
double run_typographic_bounds(Id run, Range range, double* ascent, double* descent, double* leading) {
    const RunState* r = run_of(run);
    FontParts parts{};
    if (r == nullptr || !font_parts(r->font, parts)) return 0;
    const FaceMetrics& m = parts.face->metrics();
    const double s = parts.size / m.units_per_em;
    if (ascent != nullptr) *ascent = m.ascent * s;
    if (descent != nullptr) *descent = m.descent * s;
    if (leading != nullptr) *leading = m.line_gap * s;
    std::vector<double> widths(r->advances.size());
    copy_range(r->advances, range, widths.data());
    double width = 0;
    for (double w : widths) width += w;
    return width;
}

}  // namespace

void define_lines(loader::HostLibrary& library) {
    ensure_classes();
    define(library, "_CTTypesetterCreateWithAttributedStringAndOptions", &typesetter_create);
    define(library, "_CTTypesetterCreateLine", &typesetter_create_line);
    define(library, "_CTLineCreateWithAttributedString", &line_create);
    define(library, "_CTLineGetGlyphRuns", &line_glyph_runs);
    define(library, "_CTLineGetTrailingWhitespaceWidth", &line_trailing_whitespace);
    define(library, "_CTLineDraw", &line_draw);
    define(library, "_CTFontDrawGlyphs", &font_draw_glyphs);
    define(library, "_CTFontCreatePathForGlyph", &font_create_path_for_glyph);
    define(library, "_CTRunGetGlyphCount", &run_glyph_count);
    define(library, "_CTRunGetGlyphs", &run_glyphs);
    define(library, "_CTRunGetGlyphsPtr", &run_glyphs_ptr);
    define(library, "_CTRunGetPositions", &run_positions);
    define(library, "_CTRunGetPositionsPtr", &run_positions_ptr);
    define(library, "_CTRunGetStringIndices", &run_indices);
    define(library, "_CTRunGetStringIndicesPtr", &run_indices_ptr);
    define(library, "_CTRunGetStringRange", &run_string_range);
    define(library, "_CTRunGetStatus", &run_status);
    define(library, "_CTRunGetAttributes", &run_attributes);
    define(library, "_CTRunGetTypographicBounds", &run_typographic_bounds);
}

}  // namespace nightcap::darwin::text
