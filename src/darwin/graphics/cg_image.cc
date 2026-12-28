// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CGImage, kept as premultiplied ARGB words, and the bitmap formats CG reads and writes.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>

#include "coretext/text.h"
#include "graphics/cg.h"
#include "nightcap/perf/trace.h"
#include "registry.h"

namespace nightcap::darwin::cg {
namespace {

fnd::Class g_image_class;

// Shared by an image and its copies in other color spaces. Pixels already in our layout stay in their provider until
// something needs them all.
struct Storage {
    Pixels pixels;
    Id provider = nullptr;
    const std::uint32_t* borrowed = nullptr;
    std::size_t stride = 0;
    std::uint32_t opaque = 0;
    std::once_flag converted;

    ~Storage() {
        if (provider != nullptr) objc::release(provider);
    }
    PixelView view() const {
        if (borrowed != nullptr) return {borrowed, pixels.width, pixels.height, stride, opaque, false};
        return {pixels.argb.data(), pixels.width, pixels.height, pixels.width, 0, pixels.mask};
    }
    const Pixels& all() {
        if (borrowed == nullptr) return pixels;
        std::call_once(converted, [this] {
            pixels.argb.resize(pixels.width * pixels.height);
            for (std::size_t y = 0; y < pixels.height; ++y) {
                std::transform(borrowed + y * stride, borrowed + y * stride + pixels.width,
                               pixels.argb.data() + y * pixels.width, [this](std::uint32_t w) { return w | opaque; });
            }
        });
        return pixels;
    }
};
struct ImageState {
    std::shared_ptr<Storage> storage;
};
ImageState* image_state(Id image) {
    return fnd::is_kind(image, g_image_class) ? fnd::state<ImageState>(image) : nullptr;
}

std::uint32_t alpha_of(const Format& f) { return f.info & kAlphaMask; }
bool alpha_first(std::uint32_t alpha) {
    return alpha == kPremultipliedFirst || alpha == kAlphaFirst || alpha == kNoneSkipFirst;
}
bool alpha_opaque(std::uint32_t alpha) {
    return alpha == kAlphaNone || alpha == kNoneSkipFirst || alpha == kNoneSkipLast;
}
std::uint32_t mul(std::uint32_t c, std::uint32_t a) { return (c * a + 127) / 255; }
std::uint32_t pack(std::uint32_t a, std::uint32_t r, std::uint32_t g, std::uint32_t b) {
    return a << 24 | r << 16 | g << 8 | b;
}

void ensure_class() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_image_class = fnd::Builder("CGImage", &objc::g_nsobject_class)
                            .ivar("_impl")
                            .method("dealloc", dealloc_state<ImageState>)
                            .method("_cfTypeID", type_id<kImageTypeId>)
                            .finish();
    });
}

std::size_t row_bytes(const Format& f) { return (f.width * f.bits_per_pixel + 7) / 8; }

Id image_from(std::shared_ptr<Storage> storage) {
    ensure_class();
    Id self = fnd::make_instance(g_image_class);
    fnd::state_slot(self) = new ImageState{std::move(storage)};
    return self;
}

bool holds_format(const Format& f, std::span<const std::uint8_t> bytes) {
    if (f.height == 0 || f.width > SIZE_MAX / 32) return false;
    if (!format_supported(f)) return false;
    std::size_t span = 0, pixels = 0;
    if (__builtin_mul_overflow(f.bytes_per_row, f.height - 1, &span) ||
        __builtin_add_overflow(span, row_bytes(f), &span) || __builtin_mul_overflow(f.width, f.height, &pixels)) {
        return false;
    }
    return bytes.size() >= span;
}

// Premultiplied ARGB words, or the same without alpha: how Qt keeps a window's widgets.
bool in_our_layout(const Format& f, std::span<const std::uint8_t> bytes) {
    const std::uint32_t alpha = alpha_of(f);
    return f.bits_per_pixel == 32 && (f.info & kByteOrderMask) == kByteOrder32Little &&
           (alpha == kPremultipliedFirst || alpha == kNoneSkipFirst) && f.bytes_per_row % 4 == 0 &&
           reinterpret_cast<std::uintptr_t>(bytes.data()) % 4 == 0;
}

void read_into(const Format& f, std::span<const std::uint8_t> bytes, Pixels& out) {
    out.width = f.width, out.height = f.height;
    out.argb.resize(f.width * f.height);
    for (std::size_t y = 0; y < f.height; ++y) {
        const std::uint8_t* row = bytes.data() + y * f.bytes_per_row;
        for (std::size_t x = 0; x < f.width; ++x) out.argb[y * f.width + x] = read_pixel(row, x, f);
    }
}

Id image_create(std::size_t width, std::size_t height, std::size_t bpc, std::size_t bpp, std::size_t bpr, Id space,
                std::uint32_t info, Id provider, const double*, bool, std::int32_t) {
    Format f{width, height, bpc, bpp, bpr, info, space_model(space)};
    if (alpha_of(f) != kAlphaOnly && f.model == kUnknown) return nullptr;
    const auto bytes = text::provider_bytes(provider);
    if (!bytes || !holds_format(f, *bytes)) return nullptr;
    auto storage = std::make_shared<Storage>();
    if (in_our_layout(f, *bytes)) {
        storage->pixels.width = width, storage->pixels.height = height;
        storage->provider = objc::retain(provider);
        storage->borrowed = reinterpret_cast<const std::uint32_t*>(bytes->data());
        storage->stride = bpr / 4;
        storage->opaque = alpha_opaque(alpha_of(f)) ? 0xff000000u : 0;
    } else {
        perf::TraceScope trace(perf::ActiveProfileTrace(), "convert picture", "window");
        trace.Arg("width", static_cast<std::int64_t>(width));
        trace.Arg("height", static_cast<std::int64_t>(height));
        read_into(f, *bytes, storage->pixels);
    }
    return image_from(std::move(storage));
}

Id image_mask_create(std::size_t width, std::size_t height, std::size_t bpc, std::size_t bpp, std::size_t bpr,
                     Id provider, const double* decode, bool) {
    const Format f{width, height, bpc, bpp, bpr, kAlphaNone, kMonochrome};
    const auto bytes = text::provider_bytes(provider);
    if (!bytes || !holds_format(f, *bytes)) return nullptr;
    Pixels pixels;
    read_into(f, *bytes, pixels);
    // A mask paints where its samples are 0, unless the decode array flips them.
    const bool flipped = decode != nullptr && decode[0] > decode[1];
    for (std::uint32_t& word : pixels.argb) {
        const std::uint32_t sample = word & 0xff;
        word = (flipped ? sample : 255 - sample) << 24;
    }
    pixels.mask = true;
    return new_image(std::move(pixels));
}

Id image_copy_with_space(Id image, Id space) {
    const ImageState* source = image_state(image);
    if (source == nullptr || source->storage->pixels.mask || space_model(space) == kUnknown) return nullptr;
    return image_from(source->storage);
}

Id image_in_rect(Id image, Rect rect) {
    const std::optional<PixelView> source = image_view(image);
    if (!source) return nullptr;
    rect = standardize(rect);
    const auto clampw = [&](double v) { return static_cast<std::size_t>(std::clamp(v, 0.0, double(source->width))); };
    const auto clamph = [&](double v) { return static_cast<std::size_t>(std::clamp(v, 0.0, double(source->height))); };
    const std::size_t x0 = clampw(std::floor(rect.origin.x)), x1 = clampw(std::ceil(rect.origin.x + rect.size.width));
    const std::size_t y0 = clamph(std::floor(rect.origin.y)), y1 = clamph(std::ceil(rect.origin.y + rect.size.height));
    if (x1 <= x0 || y1 <= y0) return nullptr;
    auto piece = std::make_shared<Storage>();
    Pixels& copy = piece->pixels;
    copy.width = x1 - x0, copy.height = y1 - y0, copy.mask = source->mask;
    copy.argb.reserve(copy.width * copy.height);
    for (std::size_t y = y0; y < y1; ++y) {
        const std::uint32_t* row = source->argb + y * source->stride;
        std::transform(row + x0, row + x1, std::back_inserter(copy.argb),
                       [&](std::uint32_t w) { return w | source->opaque; });
    }
    return image_from(std::move(piece));
}

std::size_t image_width(Id image) {
    const std::optional<PixelView> p = image_view(image);
    return p ? p->width : 0;
}
std::size_t image_height(Id image) {
    const std::optional<PixelView> p = image_view(image);
    return p ? p->height : 0;
}
bool image_is_mask(Id image) {
    const std::optional<PixelView> p = image_view(image);
    return p && p->mask;
}
void image_release(Id image) {
    if (image != nullptr) objc::release(image);
}

}  // namespace

bool format_supported(const Format& f) {
    if (f.width == 0 || (f.info & kFloatComponents) != 0 || f.bytes_per_row < row_bytes(f)) return false;
    const std::uint32_t alpha = alpha_of(f);
    if (f.bits_per_component == 1) return f.bits_per_pixel == 1 && alpha == kAlphaNone && f.model == kMonochrome;
    if (f.bits_per_component != 8) return false;
    switch (f.bits_per_pixel) {
    case 32: return f.model == kRgb && alpha != kAlphaNone && alpha != kAlphaOnly;
    case 24: return f.model == kRgb && alpha == kAlphaNone;
    case 8: return alpha == kAlphaOnly || (alpha == kAlphaNone && f.model == kMonochrome);
    default: return false;
    }
}

std::uint32_t read_pixel(const std::uint8_t* row, std::size_t x, const Format& f) {
    const std::uint32_t alpha = alpha_of(f);
    switch (f.bits_per_pixel) {
    case 1: {
        const std::uint32_t g = (row[x >> 3] >> (7 - (x & 7))) & 1 ? 255 : 0;
        return pack(255, g, g, g);
    }
    case 8: return alpha == kAlphaOnly ? std::uint32_t{row[x]} << 24 : pack(255, row[x], row[x], row[x]);
    case 24: return pack(255, row[x * 3], row[x * 3 + 1], row[x * 3 + 2]);
    default: break;
    }
    const std::uint8_t* p = row + x * 4;
    const std::uint32_t w = (f.info & kByteOrderMask) == kByteOrder32Little
                                ? std::uint32_t{p[0]} | p[1] << 8 | p[2] << 16 | std::uint32_t{p[3]} << 24
                                : std::uint32_t{p[0]} << 24 | p[1] << 16 | p[2] << 8 | p[3];
    std::uint32_t a, r, g, b;
    if (alpha_first(alpha)) {
        a = w >> 24, r = (w >> 16) & 0xff, g = (w >> 8) & 0xff, b = w & 0xff;
    } else {
        r = w >> 24, g = (w >> 16) & 0xff, b = (w >> 8) & 0xff, a = w & 0xff;
    }
    if (alpha_opaque(alpha)) return pack(255, r, g, b);
    if (alpha == kAlphaFirst || alpha == kAlphaLast) r = mul(r, a), g = mul(g, a), b = mul(b, a);
    return pack(a, r, g, b);
}

void write_pixel(std::uint8_t* row, std::size_t x, const Format& f, std::uint32_t argb) {
    const std::uint32_t alpha = alpha_of(f);
    std::uint32_t a = argb >> 24, r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
    switch (f.bits_per_pixel) {
    case 8: row[x] = static_cast<std::uint8_t>(alpha == kAlphaOnly ? a : (r * 299 + g * 587 + b * 114) / 1000); return;
    case 24:
        row[x * 3] = static_cast<std::uint8_t>(r), row[x * 3 + 1] = static_cast<std::uint8_t>(g);
        row[x * 3 + 2] = static_cast<std::uint8_t>(b);
        return;
    case 32: break;
    default: return;
    }
    if ((alpha == kAlphaFirst || alpha == kAlphaLast) && a != 0 && a != 255) {
        r = std::min<std::uint32_t>(255, (r * 255 + a / 2) / a),
        g = std::min<std::uint32_t>(255, (g * 255 + a / 2) / a);
        b = std::min<std::uint32_t>(255, (b * 255 + a / 2) / a);
    }
    if (alpha_opaque(alpha)) a = 255;
    const std::uint32_t w = alpha_first(alpha) ? pack(a, r, g, b) : r << 24 | g << 16 | b << 8 | a;
    std::uint8_t* p = row + x * 4;
    if ((f.info & kByteOrderMask) == kByteOrder32Little) {
        p[0] = static_cast<std::uint8_t>(w), p[1] = static_cast<std::uint8_t>(w >> 8);
        p[2] = static_cast<std::uint8_t>(w >> 16), p[3] = static_cast<std::uint8_t>(w >> 24);
    } else {
        p[0] = static_cast<std::uint8_t>(w >> 24), p[1] = static_cast<std::uint8_t>(w >> 16);
        p[2] = static_cast<std::uint8_t>(w >> 8), p[3] = static_cast<std::uint8_t>(w);
    }
}

const Pixels* image_pixels(Id image) {
    const ImageState* state = image_state(image);
    return state != nullptr ? &state->storage->all() : nullptr;
}
std::optional<PixelView> image_view(Id image) {
    const ImageState* state = image_state(image);
    if (state == nullptr) return std::nullopt;
    return state->storage->view();
}

Id new_image(Pixels pixels) {
    auto storage = std::make_shared<Storage>();
    storage->pixels = std::move(pixels);
    return image_from(std::move(storage));
}

void define_images(loader::HostLibrary& library) {
    ensure_class();
    define(library, "_CGImageCreate", &image_create);
    define(library, "_CGImageMaskCreate", &image_mask_create);
    define(library, "_CGImageCreateCopyWithColorSpace", &image_copy_with_space);
    define(library, "_CGImageCreateWithImageInRect", &image_in_rect);
    define(library, "_CGImageGetWidth", &image_width);
    define(library, "_CGImageGetHeight", &image_height);
    define(library, "_CGImageIsMask", &image_is_mask);
    define(library, "_CGImageRelease", &image_release);
}

}  // namespace nightcap::darwin::cg
