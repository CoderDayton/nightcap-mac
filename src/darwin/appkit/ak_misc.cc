// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// AppKit's value classes, panels and controls. Most hold properties only: a
// control stores what the client sets and draws nothing.

#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "ak.h"
#include "graphics/cg.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/perf/trace.h"
#include "nightcap/webview/roblox_url.h"

namespace nightcap::darwin::ak {

namespace {

constexpr std::int64_t kAlertFirstButton = 1000;
std::atomic<AlertHandler> g_alert_handler{nullptr};
std::atomic<ColorHandler> g_color_handler{nullptr};
std::atomic<FileWindowHandler> g_file_window_handler{nullptr};
constexpr std::uint64_t kNotFound = ~std::uint64_t{0} >> 1;

Id fresh(Class cls) { return msg(cmsg(cls, "alloc"), "init"); }
[[gnu::always_inline]] inline Id fresh_in(const char* name) { return keep(fresh(objc::class_named(name))); }
Id self_init(Id self, Sel) { return self; }
void noop(Id, Sel) {}
void noop_object(Id, Sel, Id) {}
signed char yes(Id, Sel) { return 1; }
Id nil_object_arg(Id, Sel, Id) { return nullptr; }

Id new_color(double r, double g, double b, double a) {
    Id color = make_instance(objc::class_named("NSColor"));
    Slot& s = slot(color, "rgba");
    s.v[0] = r, s.v[1] = g, s.v[2] = b, s.v[3] = a;
    return color;
}
[[gnu::always_inline]] inline Id make_color(double r, double g, double b, double a) {
    return keep(new_color(r, g, b, a));
}
// Named colors are shared and never freed, as on macOS. Qt fills a static palette table with them at load time
// without retaining.
Id shared_color(Sel sel, Id (*create)(Sel)) {
    static std::mutex lock;
    static std::map<Sel, Id> colors;
    const std::lock_guard<std::mutex> hold(lock);
    Id& color = colors[sel];
    if (color == nullptr) color = create(sel);
    return color;
}
Id color_clear(Class, Sel sel) {
    return shared_color(sel, [](Sel) { return new_color(0, 0, 0, 0); });
}
Id color_black(Class, Sel sel) {
    return shared_color(sel, [](Sel) { return new_color(0, 0, 0, 1); });
}
Id color_white(Class, Sel sel) {
    return shared_color(sel, [](Sel) { return new_color(1, 1, 1, 1); });
}
Id color_window(Class, Sel sel) {
    return shared_color(sel, [](Sel) { return new_color(0.93, 0.93, 0.93, 1); });
}
Id color_rgb(Class, Sel, double r, double g, double b, double a) { return make_color(r, g, b, a); }
double color_red(Id self, Sel) { return slot(self, "rgba").v[0]; }
double color_green(Id self, Sel) { return slot(self, "rgba").v[1]; }
double color_blue(Id self, Sel) { return slot(self, "rgba").v[2]; }
double color_alpha(Id self, Sel) { return slot(self, "rgba").v[3]; }
void color_get_rgba(Id self, Sel, double* r, double* g, double* b, double* a) {
    const Slot& s = slot(self, "rgba");
    double* const outs[] = {r, g, b, a};
    for (int i = 0; i < 4; ++i) {
        if (outs[i] != nullptr) *outs[i] = s.v[i];
    }
}
// Every color here is device RGB already.
Id color_space_name(Id, Sel) { return constant_string("NSDeviceRGBColorSpace"); }
Id color_same(Id self, Sel, Id) { return self; }
Id color_catalog(Id self, Sel) { return object_prop(self, "catalog"); }
Id color_name(Id self, Sel) { return object_prop(self, "colorName"); }

// The light appearance's system colors, as macOS draws them.
struct SystemColor {
    std::string_view name;
    double r, g, b, a;
};
constexpr SystemColor kSystemColors[] = {
    {"textColor", 0, 0, 0, 1},
    {"labelColor", 0, 0, 0, 0.85},
    {"controlTextColor", 0, 0, 0, 0.85},
    {"headerTextColor", 0, 0, 0, 0.85},
    {"disabledControlTextColor", 0, 0, 0, 0.25},
    {"unemphasizedSelectedTextColor", 0, 0, 0, 1},
    {"alternateSelectedControlTextColor", 1, 1, 1, 1},
    {"selectedMenuItemTextColor", 1, 1, 1, 1},
    {"textBackgroundColor", 1, 1, 1, 1},
    {"controlColor", 1, 1, 1, 1},
    {"shadowColor", 0, 0, 0, 1},
    {"linkColor", 0, 0.41, 0.85, 1},
    {"selectedControlColor", 0.70, 0.84, 1, 1},
    {"alternateSelectedControlColor", 0, 0.39, 0.88, 1},
    {"keyboardFocusIndicatorColor", 0, 0.40, 0.96, 0.5},
    {"selectedContentBackgroundColor", 0, 0.39, 0.88, 1},
    {"unemphasizedSelectedContentBackgroundColor", 0.86, 0.86, 0.86, 1},
};
Id color_system(Class, Sel sel) {
    return shared_color(sel, [](Sel name) {
        for (const SystemColor& c : kSystemColors) {
            if (c.name != std::string_view(name)) continue;
            Id color = new_color(c.r, c.g, c.b, c.a);
            set_object_prop(color, "catalog", constant_string("System"));
            set_object_prop(color, "colorName", constant_string(name));
            return color;
        }
        return new_color(0, 0, 0, 1);
    });
}
Id color_alternating_backgrounds(Class, Sel sel) {
    return shared_color(sel, [](Sel) {
        return msg<Id>(array_from({make_color(1, 1, 1, 1), make_color(0.96, 0.96, 0.96, 1)}), "retain");
    });
}
// Plain colors have no pattern form; Qt probes for one and draws its image if found.
Id color_in_named_space(Id self, Sel, Id name) {
    return name != nullptr && utf8_of(name) == "NSPatternColorSpace" ? nullptr : self;
}
Id color_magenta(Class, Sel sel) {
    return shared_color(sel, [](Sel) { return new_color(1, 0, 1, 1); });
}
Id color_cmyk(Class, Sel, double c, double m, double y, double k, double a) {
    return make_color((1 - c) * (1 - k), (1 - m) * (1 - k), (1 - y) * (1 - k), a);
}
void color_get_cmyk(Id self, Sel, double* c, double* m, double* y, double* k, double* a) {
    const Slot& s = slot(self, "rgba");
    const double black = 1 - std::max({s.v[0], s.v[1], s.v[2]});
    const double ink = black < 1 ? 1 - black : 1;
    double* const outs[] = {c, m, y, k, a};
    const double values[] = {
        black < 1 ? (1 - s.v[0] - black) / ink : 0, black < 1 ? (1 - s.v[1] - black) / ink : 0,
        black < 1 ? (1 - s.v[2] - black) / ink : 0, black, s.v[3]};
    for (int i = 0; i < 5; ++i) {
        if (outs[i] != nullptr) *outs[i] = values[i];
    }
}
// Rec. 601 luma, as AppKit's calibrated white conversion.
void color_get_white(Id self, Sel, double* white, double* alpha) {
    const Slot& s = slot(self, "rgba");
    if (white != nullptr) *white = 0.299 * s.v[0] + 0.587 * s.v[1] + 0.114 * s.v[2];
    if (alpha != nullptr) *alpha = s.v[3];
}
Id color_using_type(Id self, Sel, std::int64_t) { return self; }
Id color_highlight(Id self, Sel, double level) {
    const Slot& s = slot(self, "rgba");
    const auto lift = [level](double v) { return v + (1 - v) * level; };
    return make_color(lift(s.v[0]), lift(s.v[1]), lift(s.v[2]), s.v[3]);
}
// The color keeps its CGColor, as AppKit's does, so the caller does not own it.
Id color_cg(Id self, Sel) {
    if (Id cached = object_prop(self, "cgColor")) return cached;
    const Slot& s = slot(self, "rgba");
    Id color = cg::new_rgb_color(s.v[0], s.v[1], s.v[2], s.v[3]);
    set_object_prop(self, "cgColor", color);
    objc::release(color);
    return color;
}
Id color_space(Id, Sel) { return cmsg(objc::class_named("NSColorSpace"), "deviceRGBColorSpace"); }

double font_system_size(Class, Sel) { return 13; }
double font_size_for_control(Class, Sel, std::uint64_t size) {
    constexpr double kSizes[] = {13, 11, 9, 13};
    return size < std::size(kSizes) ? kSizes[size] : 13;
}

Id font_make(Class, Sel, Id name, double size) {
    Id font = make_instance(objc::class_named("NSFont"));
    set_object_prop(font, "fontName", name);
    set_number_prop(font, "pointSize", size);
    return keep(font);
}
Id font_system(Class, Sel, double size) {
    return font_make(nullptr, nullptr, constant_string(".AppleSystemUIFont"), size);
}
Id font_family(Id self, Sel) { return object_prop(self, "fontName"); }
double font_size(Id self, Sel) { return number_prop(self, "pointSize"); }

Id image_init_size(Id self, Sel, Size size) {
    slot(self, "size").v[0] = size.width;
    slot(self, "size").v[1] = size.height;
    return self;
}
Size image_size(Id self, Sel) { return Size{slot(self, "size").v[0], slot(self, "size").v[1]}; }
Id image_named(Class cls, Sel, Id) { return keep(image_init_size(fresh(cls), nullptr, Size{16, 16})); }
Id image_with_handler(Class cls, Sel, Size size, signed char, const void*) {
    return keep(image_init_size(fresh(cls), nullptr, size));
}
// `box` without what `over` covers.
std::vector<graphics::Box> left_showing(const graphics::Box& box, std::span<const graphics::Box> over) {
    constexpr std::size_t kMost = 64;
    std::vector<graphics::Box> parts{box}, next;
    for (const graphics::Box& o : over) {
        if (parts.empty() || parts.size() > kMost) break;
        next.clear();
        for (const graphics::Box& p : parts) {
            const graphics::Box in{
                std::max(p.x0, o.x0), std::max(p.y0, o.y0), std::min(p.x1, o.x1), std::min(p.y1, o.y1)};
            if (in.empty()) {
                next.push_back(p);
                continue;
            }
            for (const graphics::Box& rest :
                 {graphics::Box{p.x0, p.y0, p.x1, in.y0}, graphics::Box{p.x0, in.y0, in.x0, in.y1},
                  graphics::Box{in.x1, in.y0, p.x1, in.y1}, graphics::Box{p.x0, in.y1, p.x1, p.y1}}) {
                if (!rest.empty()) next.push_back(rest);
            }
        }
        parts.swap(next);
    }
    return parts;
}
// Draws into the focused view's window canvas (Qt's backing store flush); with no view focused, nothing.
// `from` is in the image's space, which counts up from the bottom; a zero rect is the whole image.
void draw_in_focus(Id self, Rect to, Rect from, std::int64_t operation, double fraction, bool respect_flipped) {
    constexpr std::int64_t kCopy = 1, kSourceOver = 2;
    const std::optional<FocusTarget> target = focus_target();
    if (!target || (operation != kCopy && operation != kSourceOver)) return;
    Id cg_image = object_prop(self, "cgImage");
    const std::optional<cg::PixelView> source = cg_image != nullptr ? cg::image_view(cg_image) : std::nullopt;
    if (!source || source->mask || source->width == 0 || source->height == 0) return;
    Size size = image_size(self, nullptr);
    if (size.width <= 0 || size.height <= 0) size = {double(source->width), double(source->height)};
    if (from.size.width <= 0 || from.size.height <= 0) from = rect_of(0, 0, size.width, size.height);
    if (to.size.width <= 0 || to.size.height <= 0) return;
    const FocusTarget& t = *target;
    const double kx = double(source->width) / size.width, ky = double(source->height) / size.height;
    const double src_x = from.origin.x * kx, src_w = from.size.width * kx, src_h = from.size.height * ky;
    const double src_y = (size.height - from.origin.y - from.size.height) * ky;
    const double view_y = t.flipped ? to.origin.y : t.view.size.height - to.origin.y - to.size.height;
    const double dst_x = (t.view.origin.x + to.origin.x) * t.scale, dst_y = (t.view.origin.y + view_y) * t.scale;
    const double dst_w = to.size.width * t.scale, dst_h = to.size.height * t.scale;
    // A flipped view draws the image upside down unless the caller respects the flip.
    const bool mirrored = t.flipped && !respect_flipped;
    const auto clamp_to = [](double v, double lo, double hi) { return static_cast<int>(std::clamp(v, lo, hi)); };
    const int x0 = clamp_to(std::max(std::round(dst_x), std::round(t.view.origin.x * t.scale)), 0, t.width);
    const int y0 = clamp_to(std::max(std::round(dst_y), std::round(t.view.origin.y * t.scale)), 0, t.height);
    const int x1 = clamp_to(
        std::min(std::round(dst_x + dst_w), std::round((t.view.origin.x + t.view.size.width) * t.scale)), 0, t.width);
    const int y1 = clamp_to(
        std::min(std::round(dst_y + dst_h), std::round((t.view.origin.y + t.view.size.height) * t.scale)), 0, t.height);
    if (x0 >= x1 || y0 >= y1) return;
    perf::TraceScope trace(perf::ActiveProfileTrace(), "copy picture", "window");
    trace.Arg("width", x1 - x0);
    trace.Arg("height", y1 - y0);
    const auto alpha = static_cast<std::uint32_t>(std::lround(std::clamp(fraction, 0.0, 1.0) * 255));
    const std::vector<graphics::Box> parts = left_showing({x0, y0, x1, y1}, t.over);
    std::int64_t copied = 0;
    for (const graphics::Box& part : parts) copied += std::int64_t{part.x1 - part.x0} * (part.y1 - part.y0);
    trace.Arg("pixels", copied);
    std::uint32_t common_bits = 0xffffffffu;  // Of all the pixels drawn: solid if their alpha is still 255.
    graphics::Box changed;
    const auto row_changed = [&](int y) {
        changed.y0 = std::min(changed.y0, y);
        changed.y1 = std::max(changed.y1, y + 1);
    };
    const double skip_x = src_x + x0 - dst_x, skip_y = src_y + y0 - dst_y;
    const auto whole = [](double v) { return v == std::floor(v); };
    // Pixel for pixel, as Qt's flushes are: rows that already match, or are copied.
    if (operation == kCopy && alpha == 255 && !mirrored && src_w == dst_w && src_h == dst_h && whole(skip_x) &&
        whole(skip_y) && skip_x >= 0 && skip_y >= 0 && skip_x + (x1 - x0) <= double(source->width) &&
        skip_y + (y1 - y0) <= double(source->height)) {
        trace.Arg("direct", 1);
        for (const graphics::Box& part : parts) {
            const auto across = static_cast<std::size_t>(part.x1 - part.x0);
            changed = {part.x0, part.y1, part.x1, part.y0};
            for (int y = part.y0; y < part.y1; ++y) {
                const std::uint32_t* in =
                    source->argb +
                    (static_cast<std::size_t>(skip_y) + static_cast<std::size_t>(y - y0)) * source->stride +
                    static_cast<std::size_t>(skip_x) + static_cast<std::size_t>(part.x0 - x0);
                std::uint32_t* out =
                    t.pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(t.width) + part.x0;
                std::uint32_t differs = 0, bits = 0xffffffffu;
                for (std::size_t x = 0; x < across; ++x) {
                    const std::uint32_t p = in[x] | source->opaque;
                    differs |= p ^ out[x];
                    bits &= p;
                    out[x] = p;
                }
                common_bits &= bits;
                if (differs != 0) row_changed(y);
            }
            t.damage->Add(changed);
        }
        note_drawn({x0, y0, x1, y1}, common_bits >> 24 == 255);
        return;
    }
    std::vector<std::size_t> columns(static_cast<std::size_t>(x1 - x0));
    for (int x = x0; x < x1; ++x) {
        const double sx = src_x + (x + 0.5 - dst_x) * src_w / dst_w;
        columns[static_cast<std::size_t>(x - x0)] =
            static_cast<std::size_t>(std::clamp(sx, 0.0, double(source->width) - 1));
    }
    for (const graphics::Box& part : parts) {
        changed = {part.x0, part.y1, part.x1, part.y0};
        for (int y = part.y0; y < part.y1; ++y) {
            double sy = (y + 0.5 - dst_y) * src_h / dst_h;
            if (mirrored) sy = src_h - sy;
            const auto row = static_cast<std::size_t>(std::clamp(src_y + sy, 0.0, double(source->height) - 1));
            const std::uint32_t* in = source->argb + row * source->stride;
            std::uint32_t* out = t.pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(t.width);
            for (int x = part.x0; x < part.x1; ++x) {
                std::uint32_t p = in[columns[static_cast<std::size_t>(x - x0)]] | source->opaque;
                if (alpha != 255) {
                    const auto scale = [alpha](std::uint32_t c) { return (c * alpha + 127) / 255; };
                    p = scale(p >> 24) << 24 | scale((p >> 16) & 0xff) << 16 | scale((p >> 8) & 0xff) << 8 |
                        scale(p & 0xff);
                }
                common_bits &= p;
                const std::uint32_t a = p >> 24, before = out[x];
                if (operation == kCopy || a == 255) {
                    out[x] = p;
                } else if (a != 0 || t.under) {
                    const std::uint32_t d = t.under.value_or(before), keep = 255 - a;
                    const auto mix = [&](int shift) {
                        return (((p >> shift) & 0xff) + (((d >> shift) & 0xff) * keep + 127) / 255) << shift;
                    };
                    out[x] = mix(24) | mix(16) | mix(8) | mix(0);
                }
                if (out[x] != before) row_changed(y);
            }
        }
        t.damage->Add(changed);
    }
    if (const bool solid = common_bits >> 24 == 255; solid || operation == kCopy) note_drawn({x0, y0, x1, y1}, solid);
}
void image_draw(Id self, Sel, Rect to, Rect from, std::int64_t operation, double fraction) {
    draw_in_focus(self, to, from, operation, fraction, false);
}
void image_draw_hints(Id self, Sel, Rect to, Rect from, std::int64_t operation, double fraction,
                      signed char respect_flipped, Id) {
    draw_in_focus(self, to, from, operation, fraction, respect_flipped != 0);
}
Id image_init_cg(Id self, Sel, Id cg_image, Size size) {
    const std::optional<cg::PixelView> pixels = cg_image != nullptr ? cg::image_view(cg_image) : std::nullopt;
    if (size.width == 0 && size.height == 0 && pixels) {
        size = Size{static_cast<double>(pixels->width), static_cast<double>(pixels->height)};
    }
    set_object_prop(self, "cgImage", cg_image);
    return image_init_size(self, nullptr, size);
}
// An image made without a size takes its first rep's.
void image_add_rep(Id self, Sel, Id rep) {
    set_object_prop(self, "rep", rep);
    const Size size = image_size(self, nullptr);
    if (rep != nullptr && size.width == 0 && size.height == 0) {
        const Size from = msg<Size>(rep, "size");
        image_init_size(self, nullptr, from);
    }
}

struct Bitmap : State {
    std::vector<unsigned char> pixels;
    unsigned char* plane = nullptr;
};

Id bitmap_init(Id self, Sel, unsigned char**, std::int64_t width, std::int64_t height, std::int64_t,
               std::int64_t samples, signed char, signed char, Id, std::uint64_t, std::int64_t bytes_per_row,
               std::int64_t bits_per_pixel) {
    const std::int64_t row =
        bytes_per_row != 0 ? bytes_per_row : width * (bits_per_pixel != 0 ? bits_per_pixel / 8 : samples);
    auto* bitmap = new Bitmap;
    bitmap->pixels.assign(static_cast<std::size_t>(row * height), 0);
    bitmap->plane = bitmap->pixels.data();
    state_slot(self) = static_cast<Obj*>(bitmap);
    set_number_prop(self, "pixelsWide", static_cast<double>(width));
    set_number_prop(self, "pixelsHigh", static_cast<double>(height));
    set_number_prop(self, "bytesPerRow", static_cast<double>(row));
    return self;
}
// The image's pixels as RGBA bytes, the layout the other initializer and the cursor read.
std::vector<unsigned char> rgba_of(const cg::Pixels& source) {
    std::vector<unsigned char> rgba(source.width * source.height * 4);
    for (std::size_t i = 0; i < source.width * source.height; ++i) {
        const std::uint32_t argb = source.argb[i];
        unsigned char* p = rgba.data() + i * 4;
        p[0] = static_cast<unsigned char>(argb >> 16), p[1] = static_cast<unsigned char>(argb >> 8);
        p[2] = static_cast<unsigned char>(argb), p[3] = static_cast<unsigned char>(argb >> 24);
    }
    return rgba;
}

// Premultiplied RGBA shrunk to width x height, each pixel the mean of those it replaces.
std::vector<unsigned char> shrink(const std::vector<unsigned char>& from, std::size_t from_width,
                                  std::size_t from_height, std::size_t width, std::size_t height) {
    std::vector<unsigned char> out(width * height * 4);
    for (std::size_t y = 0; y < height; ++y) {
        const std::size_t y0 = y * from_height / height, y1 = (y + 1) * from_height / height;
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t x0 = x * from_width / width, x1 = (x + 1) * from_width / width;
            const std::size_t count = (y1 - y0) * (x1 - x0);
            for (std::size_t c = 0; c < 4; ++c) {
                std::size_t sum = 0;
                for (std::size_t v = y0; v < y1; ++v)
                    for (std::size_t u = x0; u < x1; ++u) sum += from[(v * from_width + u) * 4 + c];
                out[(y * width + x) * 4 + c] = static_cast<unsigned char>((sum + count / 2) / count);
            }
        }
    }
    return out;
}

Id bitmap_init_cg(Id self, Sel, Id cg_image) {
    const cg::Pixels* source = cg_image != nullptr ? cg::image_pixels(cg_image) : nullptr;
    if (source == nullptr || source->width == 0 || source->height == 0) return nullptr;
    auto* bitmap = new Bitmap;
    bitmap->pixels = rgba_of(*source);
    bitmap->plane = bitmap->pixels.data();
    state_slot(self) = static_cast<Obj*>(bitmap);
    set_number_prop(self, "pixelsWide", static_cast<double>(source->width));
    set_number_prop(self, "pixelsHigh", static_cast<double>(source->height));
    set_number_prop(self, "bytesPerRow", static_cast<double>(source->width * 4));
    return self;
}
unsigned char* bitmap_data(Id self, Sel) {
    auto* bitmap = dynamic_cast<Bitmap*>(static_cast<Obj*>(state_slot(self)));
    return bitmap != nullptr ? bitmap->plane : nullptr;
}
std::int64_t bitmap_wide(Id self, Sel) { return static_cast<std::int64_t>(number_prop(self, "pixelsWide")); }
std::int64_t bitmap_high(Id self, Sel) { return static_cast<std::int64_t>(number_prop(self, "pixelsHigh")); }
Size bitmap_size(Id self, Sel) {
    if (const Slot& size = slot(self, "size"); size.v[0] != 0 || size.v[1] != 0) return Size{size.v[0], size.v[1]};
    return Size{number_prop(self, "pixelsWide"), number_prop(self, "pixelsHigh")};
}
void bitmap_set_size(Id self, Sel, Size size) {
    slot(self, "size").v[0] = size.width;
    slot(self, "size").v[1] = size.height;
}

// The bitmap rep's pixels (premultiplied RGB or RGBA, AppKit's default layout), else a clear image of the image's size.
Id image_cg(Id self, Sel, Rect*, Id, Id) {
    if (Id kept = object_prop(self, "cgImage")) return kept;
    cg::Pixels pixels;
    Id rep = object_prop(self, "rep");
    const bool bitmap =
        rep != nullptr && msg<bool>(rep, "isKindOfClass:", as_id(objc::class_named("NSBitmapImageRep")));
    const unsigned char* data = bitmap ? bitmap_data(rep, nullptr) : nullptr;
    const auto width = static_cast<std::size_t>(bitmap ? number_prop(rep, "pixelsWide") : 0);
    const auto row = static_cast<std::size_t>(bitmap ? number_prop(rep, "bytesPerRow") : 0);
    const std::size_t channels = width != 0 ? row / width : 0;
    if (data != nullptr && channels >= 3) {
        pixels.width = width;
        pixels.height = static_cast<std::size_t>(number_prop(rep, "pixelsHigh"));
        pixels.argb.resize(pixels.width * pixels.height);
        for (std::size_t y = 0; y < pixels.height; ++y) {
            for (std::size_t x = 0; x < pixels.width; ++x) {
                const unsigned char* p = data + y * row + x * channels;
                const std::uint32_t alpha = channels >= 4 ? p[3] : 0xff;
                pixels.argb[y * pixels.width + x] =
                    alpha << 24 | std::uint32_t{p[0]} << 16 | std::uint32_t{p[1]} << 8 | p[2];
            }
        }
    } else {
        const Size size = image_size(self, nullptr);
        pixels.width = static_cast<std::size_t>(std::max(1.0, size.width));
        pixels.height = static_cast<std::size_t>(std::max(1.0, size.height));
        pixels.argb.assign(pixels.width * pixels.height, 0);
    }
    return keep(cg::new_image(std::move(pixels)));
}

// Bundles that Finder shows as one item.
signed char workspace_is_package(Id, Sel, Id path) {
    if (path == nullptr) return 0;
    const std::filesystem::path file(utf8_of(path));
    std::error_code error;
    if (!std::filesystem::is_directory(file, error)) return 0;
    const std::string ext = file.extension().string();
    return ext == ".app" || ext == ".bundle" || ext == ".framework" || ext == ".plugin" ? 1 : 0;
}
bool open_local_file(const std::string& path) {
    const FileHandler handler = fnd::file_handler();
    return handler != nullptr && handler(FileRequest::kOpen, path);
}
signed char workspace_open_file(Id, Sel, Id path) { return path != nullptr && open_local_file(utf8_of(path)) ? 1 : 0; }

Id shared_panel(Class cls) {
    static std::map<Class, Id> panels;
    Id& panel = panels[cls];
    if (panel == nullptr) panel = objc::retain(fresh(cls));
    return panel;
}
Id panel_shared(Class cls, Sel) { return shared_panel(cls); }
signed char panel_no(Id, Sel) { return 0; }
void noop_class_object(Class, Sel, Id) {}

Id workspace_icon(Id, Sel, Id) {
    return keep(image_init_size(fresh(objc::class_named("NSImage")), nullptr, Size{32, 32}));
}
// Workspace notifications are posted to their own center, never the default one.
Id workspace_center(Id, Sel) {
    static Id center = fresh(objc::class_named("NSNotificationCenter"));
    return center;
}

Id dock_tile(Id, Sel) {
    static Id tile = fresh(objc::class_named("NSDockTile"));
    return tile;
}

Id g_current_cursor = nullptr;
Id cursor_shared(Class cls, Sel sel) {
    // Shape numbers as Backend::set_cursor lists them; a name not here is the arrow.
    static constexpr std::pair<std::string_view, int> kShapes[] = {
        {"IBeamCursor", 1},
        {"pointingHandCursor", 2},
        {"crosshairCursor", 4},
        {"resizeLeftRightCursor", 5},
        {"_windowResizeEastWestCursor", 5},
        {"resizeUpDownCursor", 6},
        {"_windowResizeNorthSouthCursor", 6},
        {"_windowResizeNorthEastSouthWestCursor", 7},
        {"_windowResizeNorthWestSouthEastCursor", 8},
        {"operationNotAllowedCursor", 9},
        {"_moveCursor", 10},
        {"openHandCursor", 11},
        {"closedHandCursor", 12},
    };
    static Id shared[13] = {};
    const std::string_view name = sel;
    int shape = 0;
    for (const auto& [known, number] : kShapes) {
        if (name == known) shape = number;
    }
    // The Player's hands are the move arrow.
    if (shape > 10 && !host_displays()) shape = 10;
    if (shared[shape] == nullptr) {
        shared[shape] = objc::retain(fresh(cls));
        set_number_prop(shared[shape], "shape", shape);
    }
    return shared[shape];
}
Id cursor_current(Class cls, Sel) {
    return g_current_cursor != nullptr ? g_current_cursor : cursor_shared(cls, "arrowCursor");
}
std::optional<Picture> picture_of(Id cg_image, Size points) {
    const cg::Pixels* source = cg_image != nullptr ? cg::image_pixels(cg_image) : nullptr;
    if (source == nullptr || source->width == 0 || source->height == 0) return std::nullopt;
    std::vector<unsigned char> rgba = rgba_of(*source);
    std::size_t width = source->width, height = source->height;
    const auto wide = static_cast<std::size_t>(std::lround(points.width));
    const auto high = static_cast<std::size_t>(std::lround(points.height));
    if (wide != 0 && high != 0 && wide <= width && high <= height) {
        rgba = shrink(rgba, width, height, wide, high);
        width = wide, height = high;
    }
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
        const unsigned alpha = rgba[i + 3];
        if (alpha == 0 || alpha == 255) continue;
        for (std::size_t c = i; c < i + 3; ++c)
            rgba[c] = static_cast<unsigned char>(std::min(255u, (rgba[c] * 255u + alpha / 2) / alpha));
    }
    return Picture{std::move(rgba), static_cast<int>(width), static_cast<int>(height)};
}
void cursor_set(Id self, Sel) {
    if (!host_displays()) {
        g_current_cursor = self;
    } else if (self != g_current_cursor) {
        objc::retain(self);
        if (g_current_cursor != nullptr) objc::release(g_current_cursor);
        g_current_cursor = self;
    }
    if (drag_active()) return;
    const int shape = static_cast<int>(number_prop(self, "shape"));
    perf::TraceScope trace(perf::ActiveProfileTrace(), "set cursor", "cursor");
    trace.Arg("shape", shape);
    if (shape == 3) {
        const Id rep = object_prop(object_prop(self, "image"), "rep");
        const auto* bitmap = rep != nullptr ? dynamic_cast<Bitmap*>(static_cast<Obj*>(state_slot(rep))) : nullptr;
        if (bitmap != nullptr && bitmap->plane != nullptr) {
            const Slot& hot = slot(self, "hotSpot");
            appkit_backend().set_cursor(3, bitmap->plane, static_cast<int>(number_prop(rep, "pixelsWide")),
                                        static_cast<int>(number_prop(rep, "pixelsHigh")), static_cast<int>(hot.v[0]),
                                        static_cast<int>(hot.v[1]));
            return;
        }
        // An image made from a CGImage, as Qt makes its own cursors, has no representation.
        const Id image = object_prop(self, "image");
        // Qt draws its cursors in the screen's pixels; the backend shows one pixel per point.
        if (const auto picture = picture_of(object_prop(image, "cgImage"), image_size(image, nullptr))) {
            const Slot& hot = slot(self, "hotSpot");
            appkit_backend().set_cursor(3, picture->rgba.data(), picture->width, picture->height,
                                        static_cast<int>(hot.v[0]), static_cast<int>(hot.v[1]));
            return;
        }
    }
    appkit_backend().set_cursor(shape == 3 ? 0 : shape, nullptr, 0, 0, 0, 0);
}
bool g_cursor_hidden = false;
void cursor_set_hidden(bool hidden) {
    if (hidden != g_cursor_hidden) std::fprintf(stderr, "  [input] client cursor %s\n", hidden ? "hidden" : "shown");
    g_cursor_hidden = hidden;
    appkit_backend().set_cursor_visible(!hidden);
}
void cursor_hide(Class, Sel) { cursor_set_hidden(true); }
void cursor_unhide(Class, Sel) { cursor_set_hidden(false); }
Id cursor_init(Id self, Sel, Id image, Point hot) {
    set_object_prop(self, "image", image);
    slot(self, "hotSpot").v[0] = hot.x;
    slot(self, "hotSpot").v[1] = hot.y;
    set_number_prop(self, "shape", 3);
    return self;
}

Id pasteboard_general(Class cls, Sel) {
    static Id board = [cls] {
        Id made = objc::retain(fresh(cls));
        set_object_prop(made, "name", constant_string("Apple CFPasteboard general"));
        return made;
    }();
    return board;
}
// Named boards (drag, find, ...) keep their text to themselves; only the general board is the desktop clipboard.
bool private_board(Id self) { return number_prop(self, "private") != 0; }
Id pasteboard_with_name(Class cls, Sel, Id name) {
    const std::string key = name != nullptr ? utf8_of(name) : "";
    if (key.empty() || key == "Apple CFPasteboard general") return pasteboard_general(cls, nullptr);
    static std::map<std::string, Id> boards;
    Id& board = boards[key];
    if (board == nullptr) {
        board = objc::retain(fresh(cls));
        set_number_prop(board, "private", 1);
        set_object_prop(board, "name", name);
    }
    return board;
}
std::int64_t pasteboard_clear(Id self, Sel) {
    if (private_board(self)) {
        set_object_prop(self, "text", nullptr);
        return 1;
    }
    appkit_backend().set_clipboard("");
    return 1;
}
signed char pasteboard_set_string(Id self, Sel, Id text, Id) {
    if (private_board(self)) {
        Id copy = text != nullptr ? msg(text, "copy") : nullptr;
        set_object_prop(self, "text", copy);
        if (copy != nullptr) objc::release(copy);
        return 1;
    }
    appkit_backend().set_clipboard(text != nullptr ? utf8_of(text) : "");
    return 1;
}
Id pasteboard_string(Id self, Sel, Id) {
    if (private_board(self)) return object_prop(self, "text");
    const std::string text = appkit_backend().clipboard();
    return text.empty() ? nullptr : string_utf8(text);
}
constexpr const char* kStringType = "public.utf8-plain-text";
Id pasteboard_types(Id self, Sel) {
    return pasteboard_string(self, nullptr, nullptr) != nullptr ? array_from({constant_string(kStringType)})
                                                                : array_from({});
}
Id pasteboard_items(Id self, Sel) {
    Id text = pasteboard_string(self, nullptr, nullptr);
    if (text == nullptr) return array_from({});
    Id item = fresh_in("NSPasteboardItem");
    set_object_prop(item, "text", text);
    return array_from({item});
}
Id item_types(Id self, Sel) {
    return object_prop(self, "text") != nullptr ? array_from({constant_string(kStringType)}) : array_from({});
}
Id item_string(Id self, Sel, Id) { return object_prop(self, "text"); }
signed char item_set_string(Id self, Sel, Id text, Id) {
    set_object_prop(self, "text", text);
    return 1;
}
signed char pasteboard_write(Id self, Sel, Id objects) {
    const auto* items = array_items(objects);
    if (items == nullptr) return 0;
    for (Id item : *items) {
        if (is_kind(item, g_classes.string)) return pasteboard_set_string(self, nullptr, item, nullptr);
    }
    return 0;
}

Id workspace_shared(Class cls, Sel) {
    static Id workspace = objc::retain(fresh(cls));
    return workspace;
}
signed char workspace_open_url(Id, Sel, Id url) {
    Id absolute = url != nullptr ? msg(url, "absoluteString") : nullptr;
    const std::string text = absolute != nullptr ? utf8_of(absolute) : std::string();
    if (webview::is_launch_link(text)) {
        std::fputs("[nightcap] NSWorkspace openURL: join link handed to the game\n", stderr);
        open_in_app(text, "client");
        return 1;
    }
    const std::optional<webview::Url> parsed = webview::parse_url(text);
    const std::string scheme = parsed ? webview::log_token(parsed->scheme) : "none";
    if (parsed && parsed->host && (scheme == "https" || scheme == "http")) {
        const bool opened = open_in_browser(text);
        std::fprintf(stderr, "[nightcap] NSWorkspace openURL: %s host=%s in the desktop browser\n",
                     opened ? "opened" : "could not open", webview::log_token(*parsed->host).c_str());
        return opened ? 1 : 0;
    }
    if (scheme == "file" && open_local_file(utf8_of(msg(url, "path")))) {
        std::fputs("[nightcap] NSWorkspace openURL: a local file handed to the desktop\n", stderr);
        return 1;
    }
    std::fprintf(stderr, "[nightcap] NSWorkspace openURL ignored scheme=%s\n", scheme.c_str());
    return 0;
}
signed char workspace_open_with(Id, Sel, Id, Id) { return 0; }

Id running_current(Class cls, Sel) {
    static Id app = objc::retain(fresh(cls));
    return app;
}
// Studio counts the running Studios, itself included. Unless it finds exactly one, signing out waits for the others to
// close, and it drops a browser sign-in whose Studio isn't listed.
Id running_with_bundle_id(Class cls, Sel, Id wanted) {
    Id own = msg(cmsg(g_classes.bundle, "mainBundle"), "bundleIdentifier");
    if (!host_displays() || own == nullptr || wanted == nullptr || utf8_of(own) != utf8_of(wanted))
        return array_from({});
    return array_from({running_current(cls, nullptr)});
}
// The client is the only Mac app running.
Id workspace_frontmost(Id, Sel) { return running_current(objc::class_named("NSRunningApplication"), nullptr); }
std::int32_t running_pid(Id, Sel) { return getpid(); }
Id running_bundle_id(Id, Sel) { return msg(cmsg(g_classes.bundle, "mainBundle"), "bundleIdentifier"); }
Id running_name(Id, Sel) {
    return msg(cmsg(g_classes.bundle, "mainBundle"), "objectForInfoDictionaryKey:", constant_string("CFBundleName"));
}

Id alert_add_button(Id self, Sel, Id title) {
    Id button = fresh_in("NSButton");
    set_object_prop(button, "title", title);
    Id buttons = object_prop(self, "buttons");
    if (buttons == nullptr) {
        buttons = msg(cmsg(g_classes.mutable_array, "alloc"), "init");
        set_object_prop(self, "buttons", buttons);
        objc::release(buttons);
    }
    msg<void>(buttons, "addObject:", button);
    return button;
}
Id alert_buttons(Id self, Sel) {
    return object_prop(self, "buttons") != nullptr ? object_prop(self, "buttons") : array_from({});
}
std::string text_prop(Id object, const char* name) {
    Id text = object != nullptr ? object_prop(object, name) : nullptr;
    return text != nullptr ? utf8_of(text) : std::string();
}
AlertRequest alert_request(Id self) {
    AlertRequest alert{text_prop(self, "messageText"), text_prop(self, "informativeText"), {}};
    const std::string accessory = text_prop(object_prop(self, "accessoryView"), "stringValue");
    if (!accessory.empty()) alert.informative += (alert.informative.empty() ? "" : "\n\n") + accessory;
    if (const auto* buttons = array_items(object_prop(self, "buttons")); buttons != nullptr) {
        for (Id button : *buttons) alert.buttons.push_back(text_prop(button, "title"));
    }
    if (alert.buttons.empty()) alert.buttons.emplace_back("OK");
    std::fprintf(stderr, "[nightcap] NSAlert: %s\n", alert.message.c_str());
    return alert;
}
std::int64_t alert_answer(AlertHandler handler, const AlertRequest& alert) {
    const std::optional<std::size_t> picked = handler != nullptr ? handler(alert) : std::nullopt;
    if (!picked || *picked >= alert.buttons.size()) return kAlertFirstButton;
    return kAlertFirstButton + static_cast<std::int64_t>(*picked);
}
std::int64_t alert_run(Id self, Sel) {
    const AlertRequest alert = alert_request(self);
    const AlertHandler ask = g_alert_handler.load();
    if (ask == nullptr) return kAlertFirstButton;
    std::atomic<bool> done{false};
    std::int64_t answer = kAlertFirstButton;
    std::thread worker([&] {
        answer = alert_answer(ask, alert);
        done.store(true, std::memory_order_release);
        appkit_backend().wake();
    });
    app_wait_modal(done);
    worker.join();
    return answer;
}
struct SheetAnswer {
    void* block;
    std::int64_t answer;
};
void sheet_answered(void* context) {
    auto* sheet = static_cast<SheetAnswer*>(context);
    call_block<void, std::int64_t>(sheet->block, sheet->answer);
    block_release(sheet->block);
    delete sheet;
}
void alert_sheet(Id self, Sel, Id, const void* handler) {
    AlertRequest alert = alert_request(self);
    const AlertHandler ask = g_alert_handler.load();
    if (ask == nullptr) {
        if (handler != nullptr) call_block<void, std::int64_t>(handler, kAlertFirstButton);
        return;
    }
    void* block = handler != nullptr ? block_copy(handler) : nullptr;
    std::thread([ask, alert = std::move(alert), block] {
        const std::int64_t answer = alert_answer(ask, alert);
        if (block != nullptr) queue_async_f(main_queue_object(), new SheetAnswer{block, answer}, sheet_answered);
    }).detach();
}
Id panel_open(Class cls, Sel) { return keep(fresh(cls)); }
Id open_panel_open(Class cls, Sel) {
    Id panel = keep(fresh(cls));
    if (host_displays()) set_number_prop(panel, "canChooseFiles", 1);
    return panel;
}
constexpr std::int64_t kPanelCancel = 0, kPanelOk = 1;

void on_main_queue(std::function<void()> work) {
    queue_async_f(main_queue_object(), new std::function<void()>(std::move(work)), [](void* context) {
        const std::unique_ptr<std::function<void()>> run(static_cast<std::function<void()>*>(context));
        (*run)();
    });
}
bool plain_extension(const std::string& text) {
    return !text.empty() && std::ranges::all_of(text, [](unsigned char c) {
        return std::isalnum(c) != 0 || c == '.' || c == '-' || c == '_';
    });
}
// Qt writes a type as "Places (*.rbxl *.rbxlx)"; nothing when the title names no pattern.
std::optional<appkit::FileType> file_type(const std::string& title) {
    const std::size_t open = title.rfind('('), close = title.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close < open) return std::nullopt;
    appkit::FileType type{title, {}};
    std::istringstream patterns(title.substr(open + 1, close - open - 1));
    for (std::string pattern; patterns >> pattern;) {
        if (pattern == "*" || pattern == "*.*") return appkit::FileType{title, {}};
        if (pattern.starts_with("*.") && plain_extension(pattern.substr(2))) {
            type.extensions.push_back(pattern.substr(2));
        }
    }
    if (type.extensions.empty()) return std::nullopt;
    return type;
}
Id type_button(Id view) {
    if (view == nullptr) return nullptr;
    if (msg<bool>(view, "isKindOfClass:", as_id(objc::class_named("NSPopUpButton")))) return view;
    for (Id sub : S(view).subviews) {
        if (Id button = type_button(sub)) return button;
    }
    return nullptr;
}
// The type menu in the panel's accessory view, its current choice first, each with its place in the menu.
struct TypeMenu {
    Id button = nullptr;
    std::vector<std::pair<std::int64_t, appkit::FileType>> types;
};
TypeMenu type_menu(Id panel) {
    TypeMenu menu{type_button(object_prop(panel, "accessoryView")), {}};
    if (menu.button == nullptr) return menu;
    const auto count = msg<std::int64_t>(menu.button, "numberOfItems");
    const auto chosen = msg<std::int64_t>(menu.button, "indexOfSelectedItem");
    for (std::int64_t i = 0; i < count; ++i) {
        auto type = file_type(text_prop(msg(menu.button, "itemAtIndex:", i), "title"));
        if (type) menu.types.emplace_back(i, std::move(*type));
    }
    const auto current = std::ranges::find(menu.types, chosen, [](const auto& type) { return type.first; });
    if (current == menu.types.end()) return {};
    std::rotate(menu.types.begin(), current, current + 1);
    return menu;
}
bool names_one_of(const std::string& path, const std::vector<std::string>& extensions) {
    const auto same = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
    return std::ranges::any_of(extensions, [&](const std::string& extension) {
        const std::string ending = "." + extension;
        return path.size() > ending.size() &&
               std::equal(ending.begin(), ending.end(), path.end() - static_cast<std::ptrdiff_t>(ending.size()), same);
    });
}
// Whether a saved file's name lacks its type. "Map v1.2" has no type unless the panel offers every file.
bool lacks_type(const appkit::FilePanel& panel, const std::filesystem::path& file) {
    if (panel.extensions.empty()) return false;
    if (!file.has_extension()) return true;
    return !names_one_of(file.string(), panel.extensions) &&
           std::ranges::none_of(panel.types, [&](const appkit::FileType& type) {
               return type.extensions.empty() || names_one_of(file.string(), type.extensions);
           });
}
// The desktop's window doesn't say which type was chosen, so the file's extension does.
void choose_type(Id panel, const std::string& path) {
    const TypeMenu menu = type_menu(panel);
    if (menu.types.empty()) return;
    auto type =
        std::ranges::find_if(menu.types, [&](const auto& each) { return names_one_of(path, each.second.extensions); });
    if (type == menu.types.end()) {
        type = std::ranges::find_if(menu.types, [](const auto& each) { return each.second.extensions.empty(); });
    }
    if (type == menu.types.end() || type == menu.types.begin()) return;
    msg<void>(menu.button, "selectItemAtIndex:", type->first);
    const Id target = msg(menu.button, "target");
    const Sel action = msg<Sel>(menu.button, "action");
    if (target != nullptr && action != nullptr) msg<void>(target, action, menu.button);
}
appkit::FilePanel file_panel(Id self, Id window) {
    using Kind = appkit::FilePanel::Kind;
    appkit::FilePanel panel;
    if (!msg<bool>(self, "isKindOfClass:", as_id(objc::class_named("NSOpenPanel")))) {
        panel.kind = Kind::kSave;
    } else {
        const bool folders = number_prop(self, "canChooseDirectories") != 0 && number_prop(self, "canChooseFiles") == 0;
        panel.kind = folders ? Kind::kFolder : Kind::kOpen;
        panel.many = number_prop(self, "allowsMultipleSelection") != 0;
    }
    if (window == nullptr) window = key_window() != nullptr ? key_window() : main_window();
    while (window != nullptr && S(window).popup_of != nullptr) window = S(window).popup_of;
    if (window != nullptr) panel.window = S(window).backend_id;
    panel.title = text_prop(self, "title");
    panel.accept = text_prop(self, "prompt");
    if (Id folder = object_prop(self, "directoryURL")) {
        if (Id path = msg(folder, "path")) panel.folder = utf8_of(path);
    }
    if (panel.kind == Kind::kSave) panel.name = text_prop(self, "nameFieldStringValue");
    if (const auto* types = array_items(object_prop(self, "allowedFileTypes")); types != nullptr) {
        for (Id type : *types) {
            const std::string extension = utf8_of(type);
            if (plain_extension(extension)) panel.extensions.push_back(extension);
        }
    }
    if (panel.kind != Kind::kFolder) {
        for (auto& [place, type] : type_menu(self).types) panel.types.push_back(std::move(type));
    }
    return panel;
}
// `picked` runs on the main queue.
void ask_for_files(appkit::FilePanel panel, appkit::FilesPicked picked) {
    appkit_backend().pick_files(panel, [panel, picked = std::move(picked)](std::vector<std::string> paths) {
        on_main_queue([panel, picked, paths = std::move(paths)]() mutable {
            std::filesystem::path file(paths.empty() ? "" : paths.front());
            if (panel.kind == appkit::FilePanel::Kind::kSave && !file.empty() && lacks_type(panel, file)) {
                file += "." + panel.extensions.front();
                // The user was asked about replacing the name without the extension, not this file: ask again with it.
                std::error_code error;
                if (std::filesystem::exists(file, error)) {
                    panel.folder = file.parent_path().string(), panel.name = file.filename().string();
                    return ask_for_files(std::move(panel), std::move(picked));
                }
                paths = {file.string()};
            }
            picked(std::move(paths));
        });
    });
}
std::int64_t take_files(Id self, const std::vector<std::string>& paths) {
    if (paths.empty()) return kPanelCancel;
    choose_type(self, paths.front());
    std::vector<Id> urls;
    for (const std::string& path : paths) urls.push_back(url_from_path(path));
    set_object_prop(self, "URL", urls.front());
    set_object_prop(self, "URLs", array_from(urls));
    return kPanelOk;
}
std::int64_t panel_run(Id self, Sel) {
    if (!host_displays()) return kPanelCancel;
    std::atomic<bool> done{false};
    std::int64_t answer = kPanelCancel;
    ask_for_files(file_panel(self, nullptr), [&](const std::vector<std::string>& paths) {
        answer = take_files(self, paths);
        done.store(true, std::memory_order_release);
    });
    app_wait_modal(done, true);
    return answer;
}
// The question a shown panel waits on, 0 when it isn't shown. An answer to a panel closed meanwhile is dropped.
constexpr const char* kPanelAsking = "nightcapAsking";
void panel_sheet(Id self, Sel, Id window, const void* handler) {
    if (!host_displays()) return;
    static double questions = 0;
    const double question = ++questions;
    set_number_prop(self, kPanelAsking, question);
    objc::retain(self);
    void* block = handler != nullptr ? block_copy(handler) : nullptr;
    ask_for_files(file_panel(self, window), [self, block, question](const std::vector<std::string>& paths) {
        if (number_prop(self, kPanelAsking) == question) {
            set_number_prop(self, kPanelAsking, 0);
            const std::int64_t answer = take_files(self, paths);
            if (block != nullptr) call_block<void, std::int64_t>(block, answer);
        }
        if (block != nullptr) block_release(block);
        objc::release(self);
    });
}
void panel_begin(Id self, Sel, const void* handler) {
    if (host_displays()) return panel_sheet(self, nullptr, nullptr, handler);
    if (handler != nullptr) call_block<void, std::int64_t>(handler, kPanelCancel);
}
signed char panel_visible(Id self, Sel) { return number_prop(self, kPanelAsking) != 0 ? 1 : 0; }
void panel_close(Id self, Sel) { set_number_prop(self, kPanelAsking, 0); }
void panel_order_out(Id self, Sel, Id) { panel_close(self, nullptr); }

// The color panel is a picker in another process: shown while it asks, and stopped when the panel closes.
std::stop_source g_color_stop;

std::string color_text(Id color, bool with_opacity) {
    std::array<double, 4> part{1, 1, 1, 1};
    if (color != nullptr) color_get_rgba(color, nullptr, &part[0], &part[1], &part[2], &part[3]);
    std::array<int, 4> byte{};
    std::ranges::transform(part, byte.begin(),
                           [](double v) { return static_cast<int>(std::lround(std::clamp(v, 0.0, 1.0) * 255)); });
    return with_opacity ? std::format("#{:02x}{:02x}{:02x}{:02x}", byte[3], byte[0], byte[1], byte[2])
                        : std::format("#{:02x}{:02x}{:02x}", byte[0], byte[1], byte[2]);
}
Id color_from_text(const std::string& text) {
    std::uint32_t value = 0;
    const char* const end = text.data() + text.size();
    if ((text.size() != 7 && text.size() != 9) || text[0] != '#') return nullptr;
    if (const auto read = std::from_chars(text.data() + 1, end, value, 16); read.ec != std::errc() || read.ptr != end) {
        return nullptr;
    }
    if (text.size() == 7) value |= 0xff000000U;
    const auto part = [value](int shift) { return (value >> shift & 0xffU) / 255.0; };
    return make_color(part(16), part(8), part(0), part(24));
}
void color_panel_order_out(Id self, Sel, Id) {
    panel_close(self, nullptr);
    g_color_stop.request_stop();
}
void color_panel_close(Id self, Sel) {
    if (panel_visible(self, nullptr) == 0) return;
    color_panel_order_out(self, nullptr, nullptr);
    post("NSWindowWillCloseNotification", self);
}
Id color_panel_content(Id self, Sel) {
    if (object_prop(self, "contentView") == nullptr) set_object_prop(self, "contentView", fresh_in("NSView"));
    return object_prop(self, "contentView");
}
// Qt puts its own OK and Cancel into the panel and ends its dialog from them.
void press_panel_button(Id panel, const char* name) {
    const Id content = object_prop(panel, "contentView");
    const Id button = responds(content, name) ? msg(content, name) : nullptr;
    if (button == nullptr) return;
    const Id target = msg(button, "target");
    const Sel action = msg<Sel>(button, "action");
    if (target != nullptr && action != nullptr) msg<void>(target, action, button);
}
void color_panel_answered(Id panel, const std::optional<std::string>& answer) {
    const Id color = answer ? color_from_text(*answer) : nullptr;
    if (color != nullptr) {
        set_object_prop(panel, "color", color);
        post("NSColorPanelColorDidChangeNotification", panel);
    }
    press_panel_button(panel, color != nullptr ? "okButton" : "cancelButton");
    color_panel_close(panel, nullptr);
}
void color_panel_show(Id self, Sel, Id) {
    const ColorHandler ask = g_color_handler.load();
    if (!host_displays() || ask == nullptr || panel_visible(self, nullptr) != 0) return;
    static double questions = 0;
    const double question = ++questions;
    set_number_prop(self, kPanelAsking, question);
    g_color_stop = std::stop_source();
    // Asked on the next turn, so a color set right after the panel is shown counts. The shared panel is never freed.
    on_main_queue([self, ask, question, stop = g_color_stop.get_token()] {
        if (stop.stop_requested()) return;
        std::string color = color_text(object_prop(self, "color"), number_prop(self, "showsAlpha") != 0);
        std::thread([self, ask, question, stop, color = std::move(color)] {
            on_main_queue([self, question, answer = ask(color, stop)] {
                if (number_prop(self, kPanelAsking) == question) color_panel_answered(self, answer);
            });
            appkit_backend().wake();
        }).detach();
    });
}
void animation_group(Class, Sel, const void* changes, const void* completion) {
    if (changes != nullptr) call_block<void, Id>(changes, fresh_in("NSAnimationContext"));
    if (completion != nullptr) call_block<void>(completion);
}
Id animation_current(Class cls, Sel) {
    static Id context = objc::retain(fresh(cls));
    return context;
}
Id appearance_current(Class cls, Sel) {
    static Id appearance = objc::retain(fresh(cls));
    return appearance;
}
Id appearance_named(Class cls, Sel, Id) { return appearance_current(cls, nullptr); }
std::atomic<appkit::Appearance> g_appearance{appkit::Appearance::kLight};
const char* appearance_constant() {
    return g_appearance.load(std::memory_order_relaxed) == appkit::Appearance::kDark ? "NSAppearanceNameDarkAqua"
                                                                                     : "NSAppearanceNameAqua";
}
Id appearance_name(Id, Sel) { return constant_string(appearance_constant()); }
Id appearance_best_match(Id, Sel, Id names) {
    const auto* items = array_items(names);
    if (items == nullptr) return nullptr;
    for (std::string_view wanted :
         {std::string_view(appearance_constant()), std::string_view("NSAppearanceNameAqua")}) {
        for (Id name : *items) {
            if (utf8_of(name) == wanted) return name;
        }
    }
    return items->empty() ? nullptr : items->front();
}

Id button_make(Class cls, Sel, Id image, Id target, Sel action) {
    Id button = keep(fresh(cls));
    set_object_prop(button, "image", image);
    set_link_prop(button, "target", target);
    set_number_prop(button, "action", static_cast<double>(reinterpret_cast<std::uintptr_t>(action)));
    return button;
}
Id label_make(Class cls, Sel, Id text) {
    Id label = keep(fresh(cls));
    set_object_prop(label, "stringValue", text);
    return label;
}
std::int32_t text_int_value(Id self, Sel) { return static_cast<std::int32_t>(number_prop(self, "doubleValue")); }
// Returns the previous mask; AppKit's default is left mouse up.
std::int64_t control_send_action_on(Id self, Sel, std::int64_t mask) {
    constexpr double kLeftMouseUpMask = 1 << 2;
    const double previous = number_prop(self, "sendActionOn");
    set_number_prop(self, "sendActionOn", static_cast<double>(mask));
    return static_cast<std::int64_t>(previous != 0 ? previous : kLeftMouseUpMask);
}
std::int64_t text_integer_value(Id self, Sel) { return static_cast<std::int64_t>(number_prop(self, "doubleValue")); }
void stack_add_view(Id self, Sel, Id view, std::int64_t) { msg<void>(self, "addSubview:", view); }
std::u16string text_of(Id self) {
    Id string = object_prop(self, "string");
    return string != nullptr ? utf16_of(string) : std::u16string();
}
NSRange text_selected_range(Id self, Sel) {
    return NSRange{
        static_cast<std::uint64_t>(number_prop(self, "selectionLocation")),
        static_cast<std::uint64_t>(number_prop(self, "selectionLength"))};
}
void text_select(Id self, std::size_t location, std::size_t length) {
    set_number_prop(self, "selectionLocation", static_cast<double>(location));
    set_number_prop(self, "selectionLength", static_cast<double>(length));
}
void text_notify(Id self, const char* name, const char* delegate_selector) {
    Id note = cmsg(g_classes.notification, "notificationWithName:object:userInfo:", constant_string(name), self,
                   static_cast<Id>(nullptr));
    Id delegate = link_prop(self, "delegate");
    if (responds(delegate, delegate_selector)) msg<void>(delegate, delegate_selector, note);
}
bool text_has_marked(Id self) { return number_prop(self, "markedText") != 0; }
void text_mark(Id self, std::size_t location, std::size_t length) {
    set_number_prop(self, "markedText", length > 0 ? 1 : 0);
    set_number_prop(self, "markedLocation", static_cast<double>(location));
    set_number_prop(self, "markedLength", static_cast<double>(length));
}
void text_unmark_state(Id self) { text_mark(self, 0, 0); }
NSRange text_marked_range(Id self, Sel) {
    if (!text_has_marked(self)) return NSRange{kNotFound, 0};
    return NSRange{
        static_cast<std::uint64_t>(number_prop(self, "markedLocation")),
        static_cast<std::uint64_t>(number_prop(self, "markedLength"))};
}
signed char text_has_marked_text(Id self, Sel) { return text_has_marked(self) ? 1 : 0; }
NSRange text_clamp(NSRange range, std::size_t size) {
    const std::size_t location = std::min<std::size_t>(range.location, size);
    return NSRange{location, std::min<std::size_t>(range.length, size - location)};
}
NSRange text_target(Id self, NSRange replacement) {
    const std::size_t size = text_of(self).size();
    if (replacement.location != kNotFound) return text_clamp(replacement, size);
    if (text_has_marked(self)) return text_clamp(text_marked_range(self, nullptr), size);
    return text_clamp(text_selected_range(self, nullptr), size);
}
Id text_plain(Id string) { return string != nullptr && responds(string, "string") ? msg(string, "string") : string; }
void text_set_selected_range(Id self, Sel, NSRange range) {
    const NSRange clamped = text_clamp(range, text_of(self).size());
    text_select(self, clamped.location, clamped.length);
    text_notify(self, "NSTextViewDidChangeSelectionNotification", "textViewDidChangeSelection:");
}
Id text_string(Id self, Sel) {
    Id string = object_prop(self, "string");
    return string != nullptr ? string : constant_string("");
}
void text_set_string(Id self, Sel, Id string) {
    set_object_prop(self, "string", string != nullptr ? keep(new_string(utf16_of(string))) : nullptr);
    text_unmark_state(self);
    text_select(self, text_of(self).size(), 0);
}
void text_replace(Id self, Sel, NSRange range, Id with) {
    std::u16string text = text_of(self);
    const NSRange target = text_clamp(range, text.size());
    const std::u16string insert = with != nullptr ? utf16_of(with) : std::u16string();
    text.replace(target.location, target.length, insert);
    set_object_prop(self, "string", keep(new_string(text)));
    text_select(self, target.location + insert.size(), 0);
    text_notify(self, "NSTextDidChangeNotification", "textDidChange:");
    text_notify(self, "NSTextViewDidChangeSelectionNotification", "textViewDidChangeSelection:");
}
Id text_substring(Id, Sel, NSRange, NSRange*) { return nullptr; }
void text_insert_replacing(Id self, Sel, Id string, NSRange replacement) {
    if (string == nullptr) return;
    const NSRange target = text_target(self, replacement);
    text_unmark_state(self);
    msg<void>(self, "replaceCharactersInRange:withString:", target, text_plain(string));
    text_input_caret_moved(self);
}
void text_insert(Id self, Sel, Id string) { text_insert_replacing(self, nullptr, string, NSRange{kNotFound, 0}); }
void text_delete_backward(Id self, Sel, Id) {
    NSRange range = text_selected_range(self, nullptr);
    if (range.length == 0) {
        if (range.location == 0) return;
        range = NSRange{range.location - 1, 1};
    }
    msg<void>(self, "replaceCharactersInRange:withString:", range, constant_string(""));
}
void text_set_marked_text(Id self, Sel, Id string, NSRange selected, NSRange replacement) {
    const std::u16string marked = string != nullptr ? utf16_of(text_plain(string)) : std::u16string();
    const NSRange target = text_target(self, replacement);
    std::u16string text = text_of(self);
    text.replace(target.location, target.length, marked);
    set_object_prop(self, "string", keep(new_string(text)));
    text_mark(self, target.location, marked.size());
    const NSRange inside = text_clamp(selected, marked.size());
    text_select(self, target.location + inside.location, inside.length);
    text_notify(self, "NSTextDidChangeNotification", "textDidChange:");
    text_notify(self, "NSTextViewDidChangeSelectionNotification", "textViewDidChangeSelection:");
    text_input_caret_moved(self);
}
void text_unmark(Id self, Sel) { text_unmark_state(self); }
signed char text_is_editable(Id self, Sel) { return number_prop(self, "uneditable") == 0 ? 1 : 0; }
void text_set_editable(Id self, Sel, signed char editable) {
    set_number_prop(self, "uneditable", editable != 0 ? 0 : 1);
    text_input_focus_changed();
}
Rect text_first_rect(Id self, Sel, NSRange, NSRange* actual) {
    if (actual != nullptr) *actual = text_selected_range(self, nullptr);
    Rect rect = msg<Rect>(self, "convertRect:toView:", Rect{{0, 0}, S(self).frame.size}, static_cast<Id>(nullptr));
    if (Id window = S(self).window) rect.origin = window_to_screen(window, rect.origin);
    return rect;
}
Id text_valid_attributes(Id, Sel) { return array_from({}); }
// interpretKeyEvents: without key bindings: printable text is inserted, Delete
// deletes backward, and every other key is left to the responder.
void text_interpret(Id self, Sel, Id events) {
    if (text_has_marked(self)) return;
    const std::vector<Id>* list = array_items(events);
    if (list == nullptr) return;
    for (Id event : *list) {
        const std::u16string chars = utf16_of(msg(event, "characters"));
        if (msg<std::int64_t>(event, "keyCode") == 51 || chars == u"\x7f" || chars == u"\b") {
            msg<void>(self, "deleteBackward:", static_cast<Id>(nullptr));
            continue;
        }
        const bool printable = !chars.empty() && std::all_of(chars.begin(), chars.end(), [](char16_t c) {
            return c >= 0x20 && c != 0x7f && (c < 0xf700 || c > 0xf8ff);
        });
        if (printable) msg<void>(self, "insertText:", keep(new_string(chars)));
    }
}
void text_key_down(Id self, Sel, Id event) { msg<void>(self, "interpretKeyEvents:", array_from({event})); }
// The clipboard's text goes in as typed text would, so the delegate hears of it the same way.
void text_paste(Id self, Sel, Id) {
    if (msg<signed char>(self, "isEditable") == 0) return;
    const std::string text = appkit_backend().clipboard();
    if (!text.empty()) msg<void>(self, "insertText:", string_utf8(text));
}

Id tracking_init(Id self, Sel, Rect rect, std::uint64_t options, Id owner, Id info) {
    Slot& area = slot(self, "rect");
    area.v[0] = rect.origin.x, area.v[1] = rect.origin.y, area.v[2] = rect.size.width, area.v[3] = rect.size.height;
    set_number_prop(self, "options", static_cast<double>(options));
    set_link_prop(self, "owner", owner);
    set_object_prop(self, "userInfo", info);
    return self;
}

Id constraint_make(Class cls, Sel, Id first, std::int64_t, std::int64_t, Id second, std::int64_t, double multiplier,
                   double constant) {
    Id constraint = keep(fresh(cls));
    set_object_prop(constraint, "firstItem", first);
    set_object_prop(constraint, "secondItem", second);
    set_number_prop(constraint, "multiplier", multiplier);
    set_number_prop(constraint, "constant", constant);
    return constraint;
}
void constraints_activate(Class, Sel, Id) {}

}  // namespace

void rect_fill(Rect) {}

std::optional<Picture> drag_picture(Id image, Point& hot) {
    constexpr double kLargest = 256;
    if (image == nullptr) return std::nullopt;
    const Size size = image_size(image, nullptr);
    const double scale = std::min(1.0, kLargest / std::max({size.width, size.height, 1.0}));
    hot = {hot.x * scale, hot.y * scale};
    const Size shown{std::max(1.0, size.width * scale), std::max(1.0, size.height * scale)};
    return picture_of(image_cg(image, nullptr, nullptr, nullptr, nullptr), shown);
}

void show_current_cursor() { cursor_set(cursor_current(objc::class_named("NSCursor"), nullptr), nullptr); }

void define_misc() {
    Class root = &objc::g_nsobject_class;
    const auto value_class = [&](const char* name) {
        Builder b(name, root);
        b.ivar("_impl").method("dealloc", ak_dealloc);
        add_fallback(b);
        return b;
    };

    Builder color = value_class("NSColor");
    color.cmethod("clearColor", color_clear)
        .cmethod("blackColor", color_black)
        .cmethod("whiteColor", color_white)
        .cmethod("windowBackgroundColor", color_window)
        .cmethod("controlBackgroundColor", color_window)
        .cmethod("colorWithRed:green:blue:alpha:", color_rgb)
        .cmethod("colorWithSRGBRed:green:blue:alpha:", color_rgb)
        .method("redComponent", color_red)
        .method("greenComponent", color_green)
        .method("blueComponent", color_blue)
        .method("alphaComponent", color_alpha)
        .cmethod("colorWithCalibratedRed:green:blue:alpha:", color_rgb)
        .cmethod("colorWithDeviceRed:green:blue:alpha:", color_rgb)
        .cmethod("colorWithDeviceCyan:magenta:yellow:black:alpha:", color_cmyk)
        .cmethod("magentaColor", color_magenta)
        .cmethod("controlAlternatingRowBackgroundColors", color_alternating_backgrounds)
        .method("getCyan:magenta:yellow:black:alpha:", color_get_cmyk)
        .method("getWhite:alpha:", color_get_white)
        .method("colorUsingType:", color_using_type)
        .method("highlightWithLevel:", color_highlight)
        .method("CGColor", color_cg, "^{CGColor=}16@0:8")
        .method("colorSpace", color_space)
        .method("getRed:green:blue:alpha:", color_get_rgba)
        .method("colorSpaceName", color_space_name)
        .method("colorUsingColorSpaceName:", color_in_named_space)
        .method("colorUsingColorSpace:", color_same)
        .method("catalogNameComponent", color_catalog)
        .method("colorNameComponent", color_name)
        .cmethod("alternatingContentBackgroundColors", color_alternating_backgrounds);
    for (const SystemColor& c : kSystemColors) color.cmethod(std::string(c.name).c_str(), color_system);
    color.finish();

    Builder font = value_class("NSFont");
    font.cmethod("fontWithName:size:", font_make)
        .cmethod("systemFontOfSize:", font_system)
        .cmethod("boldSystemFontOfSize:", font_system)
        .method("familyName", font_family)
        .method("pointSize", font_size)
        .cmethod("systemFontSize", font_system_size)
        .cmethod("systemFontSizeForControlSize:", font_size_for_control);
    font.finish();

    Builder image = value_class("NSImage");
    image.method("initWithSize:", image_init_size)
        .method("size", image_size)
        .method("addRepresentation:", image_add_rep)
        .method("drawInRect:fromRect:operation:fraction:", image_draw)
        .method("drawInRect:fromRect:operation:fraction:respectFlipped:hints:", image_draw_hints)
        .method("initWithCGImage:size:", image_init_cg, "@40@0:8^{CGImage=}16{CGSize=dd}24")
        .cmethod("imageNamed:", image_named)
        .cmethod("imageWithSize:flipped:drawingHandler:", image_with_handler)
        .method("CGImageForProposedRect:context:hints:", image_cg,
                "^{CGImage=}40@0:8^{CGRect={CGPoint=dd}{CGSize=dd}}16@24@32");
    define_props(image, {{"template", 'b', "isTemplate"}});
    image.finish();

    Builder bitmap = value_class("NSBitmapImageRep");
    bitmap
        .method(
            "initWithBitmapDataPlanes:pixelsWide:pixelsHigh:bitsPerSample:samplesPerPixel:hasAlpha:isPlanar:"
            "colorSpaceName:"
            "bitmapFormat:bytesPerRow:bitsPerPixel:",
            bitmap_init)
        .method("initWithCGImage:", bitmap_init_cg, "@24@0:8^{CGImage=}16")
        .method("setSize:", bitmap_set_size, "v32@0:8{CGSize=dd}16")
        .method("bitmapData", bitmap_data)
        .method("pixelsWide", bitmap_wide)
        .method("pixelsHigh", bitmap_high)
        .method("size", bitmap_size);
    bitmap.finish();

    Builder cursor = value_class("NSCursor");
    for (const char* name :
         {"arrowCursor", "IBeamCursor", "pointingHandCursor", "crosshairCursor", "openHandCursor", "closedHandCursor",
          "resizeLeftRightCursor", "resizeUpDownCursor", "operationNotAllowedCursor", "dragCopyCursor",
          "dragLinkCursor", "_moveCursor", "_windowResizeEastWestCursor", "_windowResizeNorthSouthCursor",
          "_windowResizeNorthEastSouthWestCursor", "_windowResizeNorthWestSouthEastCursor"}) {
        cursor.cmethod(name, cursor_shared);
    }
    cursor.cmethod("currentCursor", cursor_current).cmethod("currentSystemCursor", cursor_current);
    cursor.cmethod("hide", cursor_hide).cmethod("unhide", cursor_unhide).method("initWithImage:hotSpot:", cursor_init);
    cursor.method("set", cursor_set).method("push", cursor_set).method("pop", noop);
    cursor.finish();

    Builder pasteboard = value_class("NSPasteboard");
    pasteboard.cmethod("generalPasteboard", pasteboard_general)
        .method("clearContents", pasteboard_clear)
        .method("setString:forType:", pasteboard_set_string)
        .method("stringForType:", pasteboard_string)
        .method("writeObjects:", pasteboard_write)
        .cmethod("pasteboardWithName:", pasteboard_with_name)
        .method("types", pasteboard_types)
        .method("pasteboardItems", pasteboard_items);
    define_props(pasteboard, {{"name", '@'}});
    pasteboard.finish();

    Builder pasteboard_item = value_class("NSPasteboardItem");
    pasteboard_item.method("types", item_types)
        .method("stringForType:", item_string)
        .method("setString:forType:", item_set_string);
    pasteboard_item.finish();

    for (const char* name : {"NSColorPanel", "NSFontPanel"}) {
        const bool colors = name == std::string_view("NSColorPanel");
        Builder panel = value_class(name);
        panel.cmethod(colors ? "sharedColorPanel" : "sharedFontPanel", panel_shared)
            .method("makeKeyAndOrderFront:", colors ? color_panel_show : noop_object)
            .method("orderFront:", colors ? color_panel_show : noop_object)
            .method("orderOut:", colors ? color_panel_order_out : noop_object)
            .method("close", colors ? color_panel_close : noop)
            .method("isVisible", colors ? panel_visible : panel_no);
        if (colors) {
            // Before the properties: a class keeps the first method given for a name.
            panel.method("contentView", color_panel_content);
            define_props(panel,
                         {{"contentView", '@'}, {"defaultButtonCell", '@'}, {"restorable", 'b', "isRestorable"}});
        }
        define_props(panel, {{"color", '@'},
                             {"showsAlpha", 'b'},
                             {"continuous", 'b', "isContinuous"},
                             {"mode", 'i'},
                             {"delegate", 'w'},
                             {"target", 'w'},
                             {"action", 'i'},
                             {"accessoryView", '@'}});
        panel.finish();
    }

    Builder workspace = value_class("NSWorkspace");
    workspace.cmethod("sharedWorkspace", workspace_shared)
        .method("openURL:", workspace_open_url)
        .method("openFile:withApplication:", workspace_open_with)
        .method("URLForApplicationToOpenURL:", nil_object_arg)
        .method("iconForFileType:", workspace_icon)
        .method("iconForFile:", workspace_icon)
        .method("isFilePackageAtPath:", workspace_is_package)
        .method("openFile:", workspace_open_file)
        .method("notificationCenter", workspace_center)
        .method("frontmostApplication", workspace_frontmost);
    workspace.finish();

    Builder tile = value_class("NSDockTile");
    tile.method("display", noop);
    define_props(tile, {{"badgeLabel", '@'}, {"contentView", '@'}, {"showsApplicationBadge", 'b'}, {"size", 's'}});
    tile.finish();
    objc::class_add_method(objc::class_named("NSApplication"), objc::sel_register("dockTile"),
                           reinterpret_cast<Imp>(dock_tile), "@16@0:8");

    Builder running = value_class("NSRunningApplication");
    running.cmethod("runningApplicationsWithBundleIdentifier:", running_with_bundle_id)
        .cmethod("currentApplication", running_current)
        .method("processIdentifier", running_pid)
        .method("bundleIdentifier", running_bundle_id)
        .method("localizedName", running_name);
    running.finish();

    Builder tracking = value_class("NSTrackingArea");
    tracking.method("initWithRect:options:owner:userInfo:", tracking_init);
    tracking.finish();

    Builder alert = value_class("NSAlert");
    alert.method("init", self_init)
        .method("addButtonWithTitle:", alert_add_button)
        .method("buttons", alert_buttons)
        .method("runModal", alert_run)
        .method("beginSheetModalForWindow:completionHandler:", alert_sheet);
    define_props(alert, {{"messageText", '@'}, {"informativeText", '@'}, {"alertStyle", 'i'}, {"accessoryView", '@'}});
    alert.finish();

    Builder save = value_class("NSSavePanel");
    save.cmethod("savePanel", panel_open)
        .method("runModal", panel_run)
        .method("beginWithCompletionHandler:", panel_begin)
        .method("beginSheetModalForWindow:completionHandler:", panel_sheet)
        .method("isVisible", panel_visible)
        .method("isSheet", panel_no)
        .method("close", panel_close)
        .method("orderOut:", panel_order_out)
        .method("setDelegate:", noop_object)
        .method("validateVisibleColumns", noop)
        .method("validateVisibleColumns:", noop_object);
    define_props(save, {{"allowedFileTypes", '@'},
                        {"nameFieldStringValue", '@'},
                        {"canCreateDirectories", 'b'},
                        {"URL", '@'},
                        {"directoryURL", '@'},
                        {"accessoryViewDisclosed", 'b', "isAccessoryViewDisclosed"},
                        {"canSelectHiddenExtension", 'b'},
                        {"extensionHidden", 'b', "isExtensionHidden"},
                        {"nameFieldLabel", '@'},
                        {"prompt", '@'},
                        {"title", '@'},
                        {"message", '@'},
                        {"accessoryView", '@'},
                        {"level", 'i'},
                        {"treatsFilePackagesAsDirectories", 'b'}});
    Class save_class = save.finish();
    Builder open("NSOpenPanel", save_class);
    open.cmethod("openPanel", open_panel_open);
    define_props(open, {{"canChooseFiles", 'b'},
                        {"canChooseDirectories", 'b'},
                        {"allowsMultipleSelection", 'b'},
                        {"URLs", '@'},
                        {"resolvesAliases", 'b'}});
    open.finish();

    Builder animation = value_class("NSAnimationContext");
    animation.cmethod("runAnimationGroup:completionHandler:", animation_group)
        .cmethod("currentContext", animation_current);
    define_props(animation, {{"duration", 'd'}, {"timingFunction", '@'}});
    animation.finish();

    Builder appearance = value_class("NSAppearance");
    appearance.cmethod("currentAppearance", appearance_current)
        .cmethod("appearanceNamed:", appearance_named)
        .method("name", appearance_name)
        .method("bestMatchFromAppearancesWithNames:", appearance_best_match)
        .cmethod("setCurrentAppearance:", noop_class_object);
    appearance.finish();

    Builder constraint = value_class("NSLayoutConstraint");
    constraint.cmethod("constraintWithItem:attribute:relatedBy:toItem:attribute:multiplier:constant:", constraint_make)
        .cmethod("activateConstraints:", constraints_activate);
    define_props(constraint, {{"constant", 'd'}, {"active", 'b', "isActive"}, {"priority", 'd'}});
    constraint.finish();
}

void define_controls() {
    Class view = objc::class_named("NSView");

    Builder control("NSControl", view);
    define_props(control, {{"target", 'w'},
                           {"action", 'i'},
                           {"enabled", 'b', "isEnabled"},
                           {"font", '@'},
                           {"alignment", 'i'},
                           {"stringValue", '@'},
                           {"doubleValue", 'd'},
                           {"tag", 'i'}});
    control.method("intValue", text_int_value)
        .method("integerValue", text_integer_value)
        .method("sizeToFit", noop)
        .method("sendActionOn:", control_send_action_on);
    define_props(control, {{"cell", '@'}, {"continuous", 'b', "isContinuous"}});
    Class control_class = control.finish();

    Builder button("NSButton", control_class);
    button.cmethod("buttonWithImage:target:action:", button_make).method("highlight:", noop_object);
    define_props(button, {{"title", '@'},
                          {"image", '@'},
                          {"alternateImage", '@'},
                          {"bordered", 'b', "isBordered"},
                          {"bezelStyle", 'i'},
                          {"buttonType", 'i'},
                          {"state", 'i'},
                          {"contentTintColor", '@'},
                          {"allowsMixedState", 'b'},
                          {"imageScaling", 'i'}});
    button.finish();

    Builder field("NSTextField", control_class);
    field.cmethod("labelWithString:", label_make);
    define_props(field, {{"editable", 'b', "isEditable"},
                         {"selectable", 'b', "isSelectable"},
                         {"bezeled", 'b', "isBezeled"},
                         {"drawsBackground", 'b'},
                         {"textColor", '@'},
                         {"backgroundColor", '@'},
                         {"placeholderString", '@'}});
    Class field_class = field.finish();
    Builder("NSSearchField", field_class).finish();

    Builder box("NSBox", view);
    define_props(box, {{"boxType", 'i'},
                       {"fillColor", '@'},
                       {"borderColor", '@'},
                       {"transparent", 'b', "isTransparent"},
                       {"contentViewMargins", 's'},
                       {"title", '@'}});
    box.finish();

    Builder stack("NSStackView", view);
    stack.method("addView:inGravity:", stack_add_view);
    define_props(stack, {{"orientation", 'i'},
                         {"spacing", 'd'},
                         {"distribution", 'i'},
                         {"alignment", 'i'},
                         {"edgeInsets", 'e'},
                         {"detachesHiddenViews", 'b'}});
    stack.finish();

    Builder progress("NSProgressIndicator", view);
    progress.method("startAnimation:", noop_object).method("stopAnimation:", noop_object);
    define_props(progress, {{"indeterminate", 'b', "isIndeterminate"},
                            {"doubleValue", 'd'},
                            {"style", 'i'},
                            {"minValue", 'd'},
                            {"maxValue", 'd'},
                            {"controlSize", 'i'}});
    progress.finish();

    Builder text("NSTextView", view);
    text.method("selectedRange", text_selected_range)
        .method("setSelectedRange:", text_set_selected_range)
        .method("markedRange", text_marked_range)
        .method("hasMarkedText", text_has_marked_text)
        .method("setMarkedText:selectedRange:replacementRange:", text_set_marked_text)
        .method("unmarkText", text_unmark)
        .method("validAttributesForMarkedText", text_valid_attributes)
        .method("firstRectForCharacterRange:actualRange:", text_first_rect)
        .method("isEditable", text_is_editable)
        .method("setEditable:", text_set_editable)
        .method("string", text_string)
        .method("setString:", text_set_string)
        .method("replaceCharactersInRange:withString:", text_replace)
        .method("insertText:", text_insert)
        .method("paste:", text_paste)
        .method("insertText:replacementRange:", text_insert_replacing)
        .method("deleteBackward:", text_delete_backward)
        .method("interpretKeyEvents:", text_interpret)
        .method("keyDown:", text_key_down)
        .method("acceptsFirstResponder", yes)
        .method("attributedSubstringForProposedRange:actualRange:", text_substring);
    define_props(text, {{"delegate", 'w'},
                        {"selectable", 'b', "isSelectable"},
                        {"fieldEditor", 'b', "isFieldEditor"},
                        {"font", '@'},
                        {"textColor", '@'},
                        {"drawsBackground", 'b'},
                        {"backgroundColor", '@'}});
    text.finish();
}

namespace {

Id g_text_input_view = nullptr;
int g_text_input_window = 0;
appkit::TextInputRect g_text_input_caret;
bool g_composing = false;

// RobloxPlayer's input view stays first responder all game and records in an ivar whether a TextBox is focused,
// without telling AppKit when that changes. Text input left on during play lets the desktop's input method take held
// keys: Plasma Keyboard turns a held A, S or D into an accent picker.
Id g_text_box_view = nullptr;
const signed char* g_text_box_flag = nullptr;
bool g_text_box_open = false;

bool wants_text_input(Id responder) {
    return responder != nullptr && is_kind(responder, objc::class_named("NSTextView")) &&
           msg<signed char>(responder, "isEditable") != 0;
}

// Qt's view is first responder whichever widget has focus, and gives a caret only while that widget takes text.
bool g_qt_focus_moved = false;
std::chrono::steady_clock::time_point g_qt_asked;

void watch_text_box(Id responder) {
    const objc::Ivar* ivar =
        responder != nullptr ? objc::class_find_ivar(objc::class_of(responder), "_hasFocusedTextbox") : nullptr;
    g_text_box_view = ivar != nullptr ? responder : nullptr;
    g_text_box_flag = ivar != nullptr ? reinterpret_cast<const signed char*>(responder) + *ivar->offset : nullptr;
    g_text_box_open = g_text_box_flag != nullptr && *g_text_box_flag != 0;
}

Rect screen_caret(Id view) {
    NSRange actual{kNotFound, 0};
    const NSRange selected = msg<NSRange>(view, "selectedRange");
    return msg<Rect>(view, "firstRectForCharacterRange:actualRange:", selected, &actual);
}

appkit::TextInputRect in_window(const Rect& screen, Id window) {
    const Rect& frame = S(window).frame;
    const Id content = S(window).content_view;
    const double content_height = content != nullptr ? S(content).frame.size.height : frame.size.height;
    appkit::TextInputRect out;
    out.x = screen.origin.x - frame.origin.x;
    out.y = content_height - (screen.origin.y - frame.origin.y) - screen.size.height;
    out.width = screen.size.width;
    out.height = screen.size.height;
    return out;
}

appkit::TextInputRect caret_rect(Id view, Id window) { return in_window(screen_caret(view), window); }

void serve_text_input(Id view, int window) {
    if (view == g_text_input_view && window == g_text_input_window) return;
    if (g_text_input_view != nullptr && g_text_input_window != 0) appkit_backend().stop_text_input(g_text_input_window);
    g_text_input_view = view;
    g_text_input_window = window;
    g_composing = false;
}

// Qt's view or a web panel: either says where its caret is, and shows an input method's unfinished text.
bool composes(Id responder) {
    return host_displays() && responder != nullptr && !is_kind(responder, objc::class_named("NSTextView")) &&
           responds(responder, "setMarkedText:selectedRange:replacementRange:") &&
           responds(responder, "firstRectForCharacterRange:actualRange:");
}

void follow_qt_focus() {
    constexpr std::chrono::milliseconds kAskEvery{30};
    const auto now = std::chrono::steady_clock::now();
    if (!g_qt_focus_moved && now - g_qt_asked < kAskEvery) return;
    g_qt_focus_moved = false;
    g_qt_asked = now;
    Id key = key_window();
    Id view = key != nullptr ? S(key).first_responder : nullptr;
    if (!composes(view)) return;
    const Rect screen = screen_caret(view);
    const bool takes_text =
        screen.origin.x != 0 || screen.origin.y != 0 || screen.size.width != 0 || screen.size.height != 0;
    // A tool panel never has the window system's keyboard; the window it opened over does.
    Id typed_in = key;
    while (S(typed_in).popup_of != nullptr) typed_in = S(typed_in).popup_of;
    const int window = takes_text ? S(typed_in).backend_id : 0;
    if (window == 0) {
        serve_text_input(nullptr, 0);
        return;
    }
    const appkit::TextInputRect caret = in_window(screen, typed_in);
    if (view == g_text_input_view && window == g_text_input_window && caret == g_text_input_caret) return;
    serve_text_input(view, window);
    g_text_input_caret = caret;
    appkit_backend().start_text_input(window, caret);
}

std::size_t utf16_units(std::string_view utf8, int code_points) {
    std::size_t units = 0;
    int seen = 0;
    for (std::size_t i = 0; i < utf8.size() && (code_points < 0 || seen < code_points); ++seen) {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        units += length == 4 ? 2 : 1;
        i += length;
    }
    return units;
}

}

bool is_qt_input(Id responder) { return composes(responder) && !is_kind(responder, objc::class_named("WKWebView")); }

void text_input_focus_changed() {
    Id key = key_window();
    Id responder = key != nullptr ? S(key).first_responder : nullptr;
    watch_text_box(responder);
    if (composes(responder)) {
        // Asked later: Qt is still moving its focus here.
        g_qt_focus_moved = true;
        if (responder != g_text_input_view) serve_text_input(nullptr, 0);
        return;
    }
    const bool between_text_boxes = g_text_box_flag != nullptr && !g_text_box_open;
    Id wanted = wants_text_input(responder) && !between_text_boxes ? responder : nullptr;
    const int window = wanted != nullptr ? S(key).backend_id : 0;
    if (wanted == g_text_input_view && window == g_text_input_window) return;
    serve_text_input(wanted, window);
    if (wanted != nullptr && window != 0) appkit_backend().start_text_input(window, caret_rect(wanted, key));
}

void text_input_follow_text_box() {
    if (g_text_box_flag != nullptr && (*g_text_box_flag != 0) != g_text_box_open) text_input_focus_changed();
    if (host_displays()) follow_qt_focus();
}

void text_input_qt_focus_moved() { g_qt_focus_moved = true; }

bool text_input_discard() {
    if (!std::exchange(g_composing, false) || g_text_input_window == 0) return false;
    appkit_backend().stop_text_input(g_text_input_window);
    appkit_backend().start_text_input(g_text_input_window, g_text_input_caret);
    return true;
}

bool text_input_finish() {
    Id view = g_text_input_view;
    if (view == nullptr && key_window() != nullptr) view = S(key_window()).first_responder;
    // Qt can still hold marked text after text input stopped, and drops every click until it is unmarked.
    const bool marked =
        composes(view) && responds(view, "hasMarkedText") && msg<signed char>(view, "hasMarkedText") != 0;
    if (!text_input_discard() && !marked) return false;
    if (responds(view, "unmarkText")) msg<void>(view, "unmarkText");
    return true;
}

void text_input_caret_moved(Id view) {
    if (view == nullptr || view != g_text_input_view || g_text_input_window == 0) return;
    if (Id window = S(view).window) appkit_backend().start_text_input(g_text_input_window, caret_rect(view, window));
}

void text_input_forget(Id object) {
    if (object != nullptr && object == g_text_box_view) watch_text_box(nullptr);
    if (object == nullptr || object != g_text_input_view) return;
    if (g_text_input_window != 0) appkit_backend().stop_text_input(g_text_input_window);
    g_text_input_view = nullptr;
    g_text_input_window = 0;
    g_composing = false;
}

void text_input_deliver(Id window, const appkit::RawEvent& event) {
    Id target = window != nullptr ? S(window).first_responder : nullptr;
    if (target == nullptr) return;
    const NSRange nowhere{kNotFound, 0};
    g_composing = host_displays() && event.kind == appkit::EventKind::kTextEditing && !event.text.empty();
    if (event.kind == appkit::EventKind::kTextInput) {
        if (event.text.empty()) return;
        if (responds(target, "insertText:replacementRange:")) {
            msg<void>(target, "insertText:replacementRange:", string_utf8(event.text), nowhere);
        } else if (responds(target, "insertText:")) {
            msg<void>(target, "insertText:", string_utf8(event.text));
        }
        return;
    }
    if (!responds(target, "setMarkedText:selectedRange:replacementRange:")) return;
    if (event.text.empty() && responds(target, "hasMarkedText") && msg<signed char>(target, "hasMarkedText") == 0)
        return;
    NSRange selected{utf16_units(event.text, -1), 0};
    if (event.selection_start >= 0) {
        const std::size_t start = utf16_units(event.text, event.selection_start);
        const std::size_t end = event.selection_length > 0
                                    ? utf16_units(event.text, event.selection_start + event.selection_length)
                                    : start;
        selected = NSRange{start, end - start};
    }
    msg<void>(target, "setMarkedText:selectedRange:replacementRange:", string_utf8(event.text), selected, nowhere);
    if (event.text.empty() && responds(target, "unmarkText")) msg<void>(target, "unmarkText");
}

}  // namespace nightcap::darwin::ak

namespace nightcap::darwin {

void set_alert_handler(AlertHandler handler) { ak::g_alert_handler.store(handler); }
void set_color_handler(ColorHandler handler) { ak::g_color_handler.store(handler); }
void set_file_window_handler(FileWindowHandler handler) { ak::g_file_window_handler.store(handler); }
FileWindowHandler file_window_handler() { return ak::g_file_window_handler.load(); }
void set_appearance(appkit::Appearance appearance) { ak::g_appearance.store(appearance, std::memory_order_relaxed); }

}
