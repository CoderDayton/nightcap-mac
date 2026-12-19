// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Affine transforms, rectangle math and CGPath.

#include <algorithm>
#include <cmath>
#include <mutex>
#include <numbers>
#include <utility>

#include "graphics/cg.h"
#include "registry.h"

namespace nightcap::darwin::cg {

Affine concat(const Affine& t1, const Affine& t2) {
    return {t1.a * t2.a + t1.b * t2.c, t1.a * t2.b + t1.b * t2.d,           t1.c * t2.a + t1.d * t2.c,
            t1.c * t2.b + t1.d * t2.d, t1.tx * t2.a + t1.ty * t2.c + t2.tx, t1.tx * t2.b + t1.ty * t2.d + t2.ty};
}

Affine invert(const Affine& t) {
    const double det = t.a * t.d - t.b * t.c;
    if (det == 0 || !std::isfinite(det)) return t;
    return {
        t.d / det, -t.b / det, -t.c / det, t.a / det, (t.c * t.ty - t.d * t.tx) / det, (t.b * t.tx - t.a * t.ty) / det};
}

Point apply(const Affine& t, Point p) { return {t.a * p.x + t.c * p.y + t.tx, t.b * p.x + t.d * p.y + t.ty}; }

Rect standardize(Rect r) {
    if (r.size.width < 0) {
        r.origin.x += r.size.width;
        r.size.width = -r.size.width;
    }
    if (r.size.height < 0) {
        r.origin.y += r.size.height;
        r.size.height = -r.size.height;
    }
    return r;
}

Rect bounding_box(const Affine& t, Rect r) {
    if (std::isinf(r.origin.x) || std::isinf(r.origin.y)) return r;
    r = standardize(r);
    const Point corners[4] = {
        apply(t, r.origin), apply(t, {r.origin.x + r.size.width, r.origin.y}),
        apply(t, {r.origin.x, r.origin.y + r.size.height}),
        apply(t, {r.origin.x + r.size.width, r.origin.y + r.size.height})};
    double x0 = corners[0].x, x1 = x0, y0 = corners[0].y, y1 = y0;
    for (const Point& p : corners) {
        x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
    }
    return {{x0, y0}, {x1 - x0, y1 - y0}};
}

void PathData::move(Point p) {
    elements.push_back({kMoveTo, {p}});
    start = current = p;
}
void PathData::line(Point p) {
    if (elements.empty()) return move(p);
    elements.push_back({kLineTo, {p}});
    current = p;
}
void PathData::quad(Point control, Point end) {
    if (elements.empty()) move(control);
    elements.push_back({kQuadTo, {control, end}});
    current = end;
}
void PathData::curve(Point c1, Point c2, Point end) {
    if (elements.empty()) move(c1);
    elements.push_back({kCurveTo, {c1, c2, end}});
    current = end;
}
void PathData::close() {
    if (elements.empty() || elements.back().type == kClose) return;
    elements.push_back({kClose, {}});
    current = start;
}
void PathData::rect(Rect r) {
    move(r.origin);
    line({r.origin.x + r.size.width, r.origin.y});
    line({r.origin.x + r.size.width, r.origin.y + r.size.height});
    line({r.origin.x, r.origin.y + r.size.height});
    close();
}

void PathData::arc(Point center, double radius, double start_angle, double end_angle, bool clockwise) {
    constexpr double kTurn = 2 * std::numbers::pi;
    double sweep = end_angle - start_angle;
    if (clockwise) {
        while (sweep > 0) sweep -= kTurn;
        sweep = std::max(sweep, -kTurn);
    } else {
        while (sweep < 0) sweep += kTurn;
        sweep = std::min(sweep, kTurn);
    }
    const auto at = [&](double angle) {
        return Point{center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)};
    };
    const Point first = at(start_angle);
    if (elements.empty() || elements.back().type == kClose) {
        move(first);
    } else {
        line(first);
    }
    const int segments = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / (kTurn / 4) - 1e-9)));
    const double step = sweep / segments;
    const double k = 4.0 / 3.0 * std::tan(step / 4) * radius;
    for (int i = 0; i < segments; ++i) {
        const double a0 = start_angle + step * i, a1 = a0 + step;
        const Point p0 = at(a0), p3 = at(a1);
        curve({p0.x - k * std::sin(a0), p0.y + k * std::cos(a0)}, {p3.x + k * std::sin(a1), p3.y - k * std::cos(a1)},
              p3);
    }
}

void PathData::transform(const Affine& t) {
    for (PathElement& element : elements) {
        for (Point& p : element.points) p = apply(t, p);
    }
    start = apply(t, start);
    current = apply(t, current);
}

Rect PathData::bounds() const {
    if (elements.empty()) return kNullRect;
    double x0 = kInfinity, y0 = kInfinity, x1 = -kInfinity, y1 = -kInfinity;
    for (const PathElement& element : elements) {
        const int count = element.type == kCurveTo ? 3 : element.type == kQuadTo ? 2 : element.type == kClose ? 0 : 1;
        for (int i = 0; i < count; ++i) {
            x0 = std::min(x0, element.points[i].x), x1 = std::max(x1, element.points[i].x);
            y0 = std::min(y0, element.points[i].y), y1 = std::max(y1, element.points[i].y);
        }
    }
    return {{x0, y0}, {x1 - x0, y1 - y0}};
}

namespace {

fnd::Class g_path_class;

Point mapped(const Affine* t, double x, double y) { return t != nullptr ? apply(*t, {x, y}) : Point{x, y}; }

Affine invert_export(Affine t) { return invert(t); }
Affine concat_export(Affine t1, Affine t2) { return concat(t1, t2); }
Affine make_scale(double sx, double sy) { return {sx, 0, 0, sy, 0, 0}; }
Affine make_translation(double tx, double ty) { return {1, 0, 0, 1, tx, ty}; }
Affine scale(Affine t, double sx, double sy) { return concat(make_scale(sx, sy), t); }
Affine translate(Affine t, double tx, double ty) { return concat(make_translation(tx, ty), t); }
Rect rect_apply(Rect r, Affine t) { return bounding_box(t, r); }
double rect_max_y(Rect r) { return standardize(r).origin.y + std::abs(r.size.height); }
double rect_mid_x(Rect r) { return standardize(r).origin.x + std::abs(r.size.width) / 2; }
double rect_mid_y(Rect r) { return standardize(r).origin.y + std::abs(r.size.height) / 2; }
bool rect_equal(Rect a, Rect b) {
    a = standardize(a), b = standardize(b);
    return a.origin.x == b.origin.x && a.origin.y == b.origin.y && a.size.width == b.size.width &&
           a.size.height == b.size.height;
}
Rect rect_inset(Rect r, double dx, double dy) {
    r = standardize(r);
    r = {{r.origin.x + dx, r.origin.y + dy}, {r.size.width - 2 * dx, r.size.height - 2 * dy}};
    return r.size.width < 0 || r.size.height < 0 ? kNullRect : r;
}

Id path_create_mutable() { return new_path({}); }
void path_move(Id path, const Affine* t, double x, double y) {
    if (PathData* data = path_data(path)) data->move(mapped(t, x, y));
}
void path_line(Id path, const Affine* t, double x, double y) {
    if (PathData* data = path_data(path)) data->line(mapped(t, x, y));
}
void path_quad(Id path, const Affine* t, double cx, double cy, double x, double y) {
    if (PathData* data = path_data(path)) data->quad(mapped(t, cx, cy), mapped(t, x, y));
}
void path_curve(Id path, const Affine* t, double c1x, double c1y, double c2x, double c2y, double x, double y) {
    if (PathData* data = path_data(path)) data->curve(mapped(t, c1x, c1y), mapped(t, c2x, c2y), mapped(t, x, y));
}
void path_add_rect(Id path, const Affine* t, Rect r) {
    PathData* data = path_data(path);
    if (data == nullptr) return;
    PathData piece;
    piece.rect(r);
    if (t != nullptr) piece.transform(*t);
    data->elements.insert(data->elements.end(), piece.elements.begin(), piece.elements.end());
    data->start = data->current = piece.start;
}
void path_add_arc(Id path, const Affine* t, double x, double y, double radius, double start, double end,
                  bool clockwise) {
    PathData* data = path_data(path);
    if (data == nullptr) return;
    if (t == nullptr) return data->arc({x, y}, radius, start, end, clockwise);
    // The arc is built untransformed and mapped whole, so a skewing matrix bends it as CG's does.
    PathData piece;
    if (!data->empty() && data->elements.back().type != kClose) piece.move(apply(invert(*t), data->current));
    piece.arc({x, y}, radius, start, end, clockwise);
    piece.transform(*t);
    auto first = piece.elements.begin();
    if (!data->empty() && data->elements.back().type != kClose) {
        ++first;
        if (first != piece.elements.end() && first->type == kLineTo) {
            data->line(first->points[0]);
            ++first;
        }
    }
    for (; first != piece.elements.end(); ++first) {
        if (first->type == kMoveTo) {
            data->move(first->points[0]);
        } else {
            data->curve(first->points[0], first->points[1], first->points[2]);
        }
    }
}
void path_close(Id path) {
    if (PathData* data = path_data(path)) data->close();
}
void path_release(Id path) {
    if (path != nullptr) objc::release(path);
}
Rect path_bounding_box(Id path) {
    const PathData* data = path_data(path);
    return data != nullptr ? data->bounds() : kNullRect;
}

struct ElementView {
    std::int32_t type;
    Point* points;
};
using Applier = void (*)(void* info, const ElementView* element);
void path_apply(Id path, void* info, Applier function) {
    const PathData* data = path_data(path);
    if (data == nullptr || function == nullptr) return;
    const std::vector<PathElement> snapshot = data->elements;
    for (const PathElement& element : snapshot) {
        Point points[3] = {element.points[0], element.points[1], element.points[2]};
        const ElementView view{element.type, points};
        function(info, &view);
    }
}

Id path_with_rounded_rect(Rect r, double cw, double ch, const Affine* t) {
    r = standardize(r);
    cw = std::clamp(cw, 0.0, r.size.width / 2);
    ch = std::clamp(ch, 0.0, r.size.height / 2);
    constexpr double kKappa = 0.5522847498;
    const double x0 = r.origin.x, y0 = r.origin.y, x1 = x0 + r.size.width, y1 = y0 + r.size.height;
    const double kx = cw * kKappa, ky = ch * kKappa;
    PathData data;
    data.move({x0 + cw, y0});
    data.line({x1 - cw, y0});
    data.curve({x1 - cw + kx, y0}, {x1, y0 + ch - ky}, {x1, y0 + ch});
    data.line({x1, y1 - ch});
    data.curve({x1, y1 - ch + ky}, {x1 - cw + kx, y1}, {x1 - cw, y1});
    data.line({x0 + cw, y1});
    data.curve({x0 + cw - kx, y1}, {x0, y1 - ch + ky}, {x0, y1 - ch});
    data.line({x0, y0 + ch});
    data.curve({x0, y0 + ch - ky}, {x0 + cw - kx, y0}, {x0 + cw, y0});
    data.close();
    if (t != nullptr) data.transform(*t);
    return new_path(std::move(data));
}

void ensure_path_class() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_path_class = fnd::Builder("CGPath", &objc::g_nsobject_class)
                           .ivar("_impl")
                           .method("dealloc", dealloc_state<PathData>)
                           .method("_cfTypeID", type_id<kPathTypeId>)
                           .finish();
    });
}

}  // namespace

PathData* path_data(Id path) {
    return path != nullptr && fnd::is_kind(path, g_path_class) ? fnd::state<PathData>(path) : nullptr;
}

Id new_path(PathData data) {
    ensure_path_class();
    Id self = fnd::make_instance(g_path_class);
    fnd::state_slot(self) = new PathData(std::move(data));
    return self;
}

void define_geometry(loader::HostLibrary& library) {
    ensure_path_class();
    define(library, "_CGAffineTransformInvert", &invert_export);
    define(library, "_CGAffineTransformConcat", &concat_export);
    define(library, "_CGAffineTransformMakeScale", &make_scale);
    define(library, "_CGAffineTransformMakeTranslation", &make_translation);
    define(library, "_CGAffineTransformScale", &scale);
    define(library, "_CGAffineTransformTranslate", &translate);
    define(library, "_CGRectApplyAffineTransform", &rect_apply);
    define(library, "_CGRectGetMaxY", &rect_max_y);
    define(library, "_CGRectGetMidX", &rect_mid_x);
    define(library, "_CGRectGetMidY", &rect_mid_y);
    define(library, "_CGRectEqualToRect", &rect_equal);
    define(library, "_CGRectInset", &rect_inset);
    define(library, "_CGPathCreateMutable", &path_create_mutable);
    define(library, "_CGPathMoveToPoint", &path_move);
    define(library, "_CGPathAddLineToPoint", &path_line);
    define(library, "_CGPathAddQuadCurveToPoint", &path_quad);
    define(library, "_CGPathAddCurveToPoint", &path_curve);
    define(library, "_CGPathAddRect", &path_add_rect);
    define(library, "_CGPathAddArc", &path_add_arc);
    define(library, "_CGPathCloseSubpath", &path_close);
    define(library, "_CGPathRelease", &path_release);
    define(library, "_CGPathGetBoundingBox", &path_bounding_box);
    define(library, "_CGPathApply", &path_apply);
    define(library, "_CGPathCreateWithRoundedRect", &path_with_rounded_rect);
}

}  // namespace nightcap::darwin::cg
