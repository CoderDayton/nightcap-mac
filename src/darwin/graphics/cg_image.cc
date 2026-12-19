// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// CGImage, kept as premultiplied ARGB words, and the bitmap formats CG reads and writes.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <utility>

#include "coretext/text.h"
#include "graphics/cg.h"
#include "registry.h"

namespace nightcap::darwin::cg {
namespace {

fnd::Class g_image_class;

struct ImageState {
    Pixels pixels;
    ~ImageState() {
        if (pixels.space != nullptr) objc::release(pixels.space);
    }
};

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

bool read_into(const Format& f, Id provider, Pixels& out) {
    const std::vector<std::uint8_t>* bytes = text::provider_bytes(provider);
    if (bytes == nullptr || f.height == 0 || f.width > SIZE_MAX / 32) return false;
    if (!format_supported(f)) return false;
    std::size_t span = 0, pixels = 0;
    if (__builtin_mul_overflow(f.bytes_per_row, f.height - 1, &span) ||
        __builtin_add_overflow(span, row_bytes(f), &span) || __builtin_mul_overflow(f.width, f.height, &pixels)) {
        return false;
    }
    if (bytes->size() < span) return false;
    out.width = f.width, out.height = f.height;
    out.argb.resize(f.width * f.height);
    for (std::size_t y = 0; y < f.height; ++y) {
        const std::uint8_t* row = bytes->data() + y * f.bytes_per_row;
        for (std::size_t x = 0; x < f.width; ++x) out.argb[y * f.width + x] = read_pixel(row, x, f);
    }
    return true;
}

Id image_create(std::size_t width, std::size_t height, std::size_t bpc, std::size_t bpp, std::size_t bpr, Id space,
                std::uint32_t info, Id provider, const double*, bool, std::int32_t) {
    Format f{width, height, bpc, bpp, bpr, info, space_model(space)};
    if (alpha_of(f) != kAlphaOnly && f.model == kUnknown) return nullptr;
    Pixels pixels;
    if (!read_into(f, provider, pixels)) return nullptr;
    pixels.space = space != nullptr ? objc::retain(space) : nullptr;
    return new_image(std::move(pixels));
}

Id image_mask_create(std::size_t width, std::size_t height, std::size_t bpc, std::size_t bpp, std::size_t bpr,
                     Id provider, const double* decode, bool) {
    Pixels pixels;
    if (!read_into({width, height, bpc, bpp, bpr, kAlphaNone, kMonochrome}, provider, pixels)) return nullptr;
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
    const Pixels* source = image_pixels(image);
    if (source == nullptr || source->mask || space_model(space) == kUnknown) return nullptr;
    Pixels copy{source->width, source->height, false, source->argb, objc::retain(space)};
    return new_image(std::move(copy));
}

Id image_in_rect(Id image, Rect rect) {
    const Pixels* source = image_pixels(image);
    if (source == nullptr) return nullptr;
    rect = standardize(rect);
    const auto clampw = [&](double v) { return static_cast<std::size_t>(std::clamp(v, 0.0, double(source->width))); };
    const auto clamph = [&](double v) { return static_cast<std::size_t>(std::clamp(v, 0.0, double(source->height))); };
    const std::size_t x0 = clampw(std::floor(rect.origin.x)), x1 = clampw(std::ceil(rect.origin.x + rect.size.width));
    const std::size_t y0 = clamph(std::floor(rect.origin.y)), y1 = clamph(std::ceil(rect.origin.y + rect.size.height));
    if (x1 <= x0 || y1 <= y0) return nullptr;
    Pixels copy{x1 - x0, y1 - y0, source->mask, {}, source->space != nullptr ? objc::retain(source->space) : nullptr};
    copy.argb.reserve(copy.width * copy.height);
    for (std::size_t y = y0; y < y1; ++y) {
        const auto row = source->argb.begin() + static_cast<std::ptrdiff_t>(y * source->width);
        copy.argb.insert(copy.argb.end(), row + static_cast<std::ptrdiff_t>(x0), row + static_cast<std::ptrdiff_t>(x1));
    }
    return new_image(std::move(copy));
}

std::size_t image_width(Id image) {
    const Pixels* p = image_pixels(image);
    return p != nullptr ? p->width : 0;
}
std::size_t image_height(Id image) {
    const Pixels* p = image_pixels(image);
    return p != nullptr ? p->height : 0;
}
bool image_is_mask(Id image) {
    const Pixels* p = image_pixels(image);
    return p != nullptr && p->mask;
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
    return fnd::is_kind(image, g_image_class) ? &fnd::state<ImageState>(image)->pixels : nullptr;
}

Id new_image(Pixels pixels) {
    ensure_class();
    Id self = fnd::make_instance(g_image_class);
    fnd::state_slot(self) = new ImageState{std::move(pixels)};
    return self;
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
