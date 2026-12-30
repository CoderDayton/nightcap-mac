// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/canvas.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace nightcap::overlay {
namespace {

float RoundBox(Point p, Point from, Point to, float radius) {
    const float half_x = (to.x - from.x) / 2.0F, half_y = (to.y - from.y) / 2.0F;
    const float corner = std::min({radius, half_x, half_y});
    const float x = std::abs(p.x - from.x - half_x) - half_x + corner;
    const float y = std::abs(p.y - from.y - half_y) - half_y + corner;
    return std::hypot(std::max(x, 0.0F), std::max(y, 0.0F)) + std::min(std::max(x, y), 0.0F) - corner;
}

float Segment(Point p, Point from, Point to) {
    const float along_x = to.x - from.x, along_y = to.y - from.y;
    const float length = along_x * along_x + along_y * along_y;
    const float t =
        length <= 0.0F ? 0.0F : std::clamp(((p.x - from.x) * along_x + (p.y - from.y) * along_y) / length, 0.0F, 1.0F);
    return std::hypot(p.x - from.x - along_x * t, p.y - from.y - along_y * t);
}

}

Canvas::Canvas(std::uint32_t width, std::uint32_t height) : bitmap_(std::make_shared<graphics::OverlayBitmap>()) {
    bitmap_->width = width;
    bitmap_->height = height;
    bitmap_->rgba.assign(std::size_t{width} * height * 4, 0);
}

void Canvas::Blend(std::uint32_t x, std::uint32_t y, Color color, float coverage) {
    const float over = color.a * coverage;
    if (over <= 0.0F) return;
    std::uint8_t* pixel = &bitmap_->rgba[(std::size_t{y} * bitmap_->width + x) * 4];
    const float under = static_cast<float>(pixel[3]) / 255.0F * (1.0F - over);
    const float whole = over + under;
    const auto mix = [&](std::uint8_t top, std::uint8_t below) {
        return static_cast<std::uint8_t>(
            std::lround((static_cast<float>(top) * over + static_cast<float>(below) * under) / whole));
    };
    pixel[0] = mix(color.r, pixel[0]);
    pixel[1] = mix(color.g, pixel[1]);
    pixel[2] = mix(color.b, pixel[2]);
    pixel[3] = static_cast<std::uint8_t>(std::lround(std::min(whole, 1.0F) * 255.0F));
}

template <typename Distance, typename Draw>
void Canvas::Cover(Point from, Point to, Distance distance, Draw draw) {
    const auto inside = [](float at, std::uint32_t size) {
        return static_cast<std::uint32_t>(std::clamp(at, 0.0F, static_cast<float>(size)));
    };
    const std::uint32_t left = inside(std::floor(from.x) - 1.0F, bitmap_->width);
    const std::uint32_t top = inside(std::floor(from.y) - 1.0F, bitmap_->height);
    const std::uint32_t right = inside(std::ceil(to.x) + 1.0F, bitmap_->width);
    const std::uint32_t bottom = inside(std::ceil(to.y) + 1.0F, bitmap_->height);
    for (std::uint32_t y = top; y < bottom; ++y) {
        for (std::uint32_t x = left; x < right; ++x) {
            const float away = distance(Point{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F});
            draw(x, y, std::clamp(0.5F - away, 0.0F, 1.0F));
        }
    }
}

template <typename Distance>
void Canvas::Fill(Point from, Point to, Color color, Distance distance) {
    Cover(from, to, distance, [&](std::uint32_t x, std::uint32_t y, float coverage) { Blend(x, y, color, coverage); });
}

void Canvas::Round(Point from, Point to, float radius, Color color) {
    Fill(from, to, color, [&](Point p) { return RoundBox(p, from, to, radius); });
}

void Canvas::Outline(Point from, Point to, float radius, float thickness, Color color) {
    Fill(from, to, color, [&](Point p) {
        const float away = RoundBox(p, from, to, radius);
        return std::max(away, -away - thickness);
    });
}

void Canvas::Carve(Point from, Point to, float radius) {
    Cover(
        from, to, [&](Point p) { return RoundBox(p, from, to, radius); },
        [&](std::uint32_t x, std::uint32_t y, float coverage) {
            std::uint8_t& alpha = bitmap_->rgba[(std::size_t{y} * bitmap_->width + x) * 4 + 3];
            alpha = static_cast<std::uint8_t>(std::lround(static_cast<float>(alpha) * (1.0F - coverage)));
        });
}

void Canvas::Disc(Point center, float radius, Color color) {
    Fill({center.x - radius, center.y - radius}, {center.x + radius, center.y + radius}, color,
         [&](Point p) { return std::hypot(p.x - center.x, p.y - center.y) - radius; });
}

void Canvas::Line(Point from, Point to, float thickness, Color color) {
    const float half = thickness / 2.0F;
    Fill({std::min(from.x, to.x) - half, std::min(from.y, to.y) - half},
         {std::max(from.x, to.x) + half, std::max(from.y, to.y) + half}, color,
         [&](Point p) { return Segment(p, from, to) - half; });
}

void Canvas::Eye(Point center, float half_width, float half_height, float thickness, Color color) {
    // The lids are the overlap of two circles.
    const float radius = (half_width * half_width + half_height * half_height) / (2.0F * half_height);
    const float apart = radius - half_height;
    Fill({center.x - half_width - thickness, center.y - half_height - thickness},
         {center.x + half_width + thickness, center.y + half_height + thickness}, color, [&](Point p) {
             const float x = p.x - center.x, y = p.y - center.y;
             const float lids = std::max(std::hypot(x, y - apart), std::hypot(x, y + apart)) - radius;
             return std::min(std::abs(lids) - thickness / 2.0F, std::hypot(x, y) - half_height * 0.45F);
         });
}

void Canvas::Text(const TextMask& text, float left, float middle, Color color) {
    const std::int64_t x0 = std::lround(left);
    const std::int64_t y0 = std::lround(middle - static_cast<float>(text.height) / 2.0F);
    for (std::uint32_t y = 0; y < text.height; ++y) {
        const std::int64_t to_y = y0 + y;
        if (to_y < 0 || to_y >= std::int64_t{bitmap_->height}) continue;
        for (std::uint32_t x = 0; x < text.width; ++x) {
            const std::int64_t to_x = x0 + x;
            if (to_x < 0 || to_x >= std::int64_t{bitmap_->width}) continue;
            Blend(static_cast<std::uint32_t>(to_x), static_cast<std::uint32_t>(to_y), color,
                  static_cast<float>(text.alpha[std::size_t{y} * text.width + x]) / 255.0F);
        }
    }
}

std::shared_ptr<const graphics::OverlayBitmap> Canvas::Take(std::uint64_t id) {
    bitmap_->id = id;
    return std::move(bitmap_);
}

}
