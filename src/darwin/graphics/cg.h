// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "appkit/ak.h"
#include "foundation/fnd.h"
#include "nightcap/loader/host_library.h"

// CoreGraphics' drawing model, shared by its files and CoreText. Every CG
// object is an Objective-C instance, so CFRetain and CFRelease work on it.
namespace nightcap::darwin::cg {

using fnd::Id;
using Point = ak::Point;
using Size = ak::Size;
using Rect = ak::Rect;

struct Affine {
    double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
};
// `first` applied, then `then`: CGAffineTransformConcat's order.
Affine concat(const Affine& first, const Affine& then);
Affine invert(const Affine& t);  // t itself when singular, as CG returns
Point apply(const Affine& t, Point p);
Rect standardize(Rect r);
Rect bounding_box(const Affine& t, Rect r);
inline constexpr double kInfinity = __builtin_inf();
inline constexpr Rect kNullRect{{kInfinity, kInfinity}, {0, 0}};

enum Element : std::int32_t { kMoveTo, kLineTo, kQuadTo, kCurveTo, kClose };
struct PathElement {
    Element type;
    Point points[3];
};
struct PathData {
    std::vector<PathElement> elements;
    Point start, current;

    bool empty() const { return elements.empty(); }
    void move(Point p);
    void line(Point p);
    void quad(Point control, Point end);
    void curve(Point c1, Point c2, Point end);
    void close();
    void rect(Rect r);
    void arc(Point center, double radius, double start_angle, double end_angle, bool clockwise);
    void transform(const Affine& t);
    Rect bounds() const;
};
PathData* path_data(Id path);

// What a CGEvent holds that an NSEvent made from it needs. `location` counts down from the main display's top.
struct MouseEvent {
    std::uint32_t type;
    std::uint64_t flags;
    Point location;
    std::int64_t button, clicks;
};
MouseEvent mouse_event(Id event);
// A +1 CGEvent. It names no source process, as one from the mouse or keyboard.
Id new_event(const MouseEvent& event, std::int64_t key);

Id new_path(PathData data);

enum Model : std::int32_t { kUnknown = -1, kMonochrome = 0, kRgb = 1, kCmyk = 2, kPattern = 6 };
Model space_model(Id space);
Model space_base_model(Id space);
std::size_t model_components(Model model);
Id device_rgb_space();
Id device_gray_space();

struct Rgba {
    double r = 0, g = 0, b = 0, a = 1;
};
Rgba to_rgba(Model model, const double* components);
// A +1 CGColor in the shared device RGB space.
Id new_rgb_color(double r, double g, double b, double a);
bool color_rgba(Id color, Rgba& out);

struct PatternCell {
    void* info;
    Rect bounds;
    Affine matrix;
    double x_step, y_step;
    bool colored;
    void (*draw)(void* info, Id context);
};
const PatternCell* pattern_cell(Id pattern);

inline constexpr std::uint32_t kAlphaMask = 0x1f, kFloatComponents = 0x100, kByteOrderMask = 0x7000;
enum Alpha : std::uint32_t {
    kAlphaNone,
    kPremultipliedLast,
    kPremultipliedFirst,
    kAlphaLast,
    kAlphaFirst,
    kNoneSkipLast,
    kNoneSkipFirst,
    kAlphaOnly
};
inline constexpr std::uint32_t kByteOrder16Little = 1u << 12, kByteOrder32Little = 2u << 12;
inline constexpr std::uint32_t kByteOrder16Big = 3u << 12, kByteOrder32Big = 4u << 12;

struct Format {
    std::size_t width = 0, height = 0, bits_per_component = 8, bits_per_pixel = 32, bytes_per_row = 0;
    std::uint32_t info = 0;
    Model model = kRgb;
};
bool format_supported(const Format& format);
std::uint32_t read_pixel(const std::uint8_t* row, std::size_t x, const Format& format);
void write_pixel(std::uint8_t* row, std::size_t x, const Format& format, std::uint32_t argb);

struct Pixels {
    std::size_t width = 0, height = 0;
    bool mask = false;
    std::vector<std::uint32_t> argb;
};
const Pixels* image_pixels(Id image);
Id new_image(Pixels pixels);
// An image's pixels where they are, which spares copying a large one to use a piece of it. `opaque` is set in every
// word: borrowed pixels without alpha hold anything there.
struct PixelView {
    const std::uint32_t* argb;
    std::size_t width, height, stride;
    std::uint32_t opaque;
    bool mask;
};
std::optional<PixelView> image_view(Id image);

bool is_context(Id context);
Affine text_matrix(Id context);
// User space to device pixels, y up.
Affine device_matrix(Id context);
void draw_text_path(Id context, const PathData& path, const Rgba* color);
void fill_shape(Id context, PathData shape, const Rgba& color);

template <typename State>
void dealloc_state(Id self, objc::Sel) {
    delete fnd::state<State>(self);
    fnd::state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
template <unsigned long Id_>
unsigned long type_id(Id, objc::Sel) {
    return Id_;
}
inline constexpr unsigned long kColorTypeId = 0x7001, kSpaceTypeId = 0x7004, kPathTypeId = 0x7005,
                               kImageTypeId = 0x7006, kContextTypeId = 0x7007, kPatternTypeId = 0x7008;

void define_geometry(loader::HostLibrary& library);
void define_colors(loader::HostLibrary& library);
void define_images(loader::HostLibrary& library);
void define_contexts(loader::HostLibrary& library);

}  // namespace nightcap::darwin::cg
