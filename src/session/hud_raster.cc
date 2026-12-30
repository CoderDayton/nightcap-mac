// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "hud_raster.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <fontconfig/fontconfig.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace nightcap::session::hud {
namespace {

constexpr const char* kBundledFont = "BuilderSans-Bold.otf";
constexpr const char* kEmojiFont = "TwemojiMozilla.ttf";

struct Point {
    float x = 0;
    float y = 0;
};

float Length(float x, float y) { return std::sqrt(x * x + y * y); }

float RoundBox(Point p, Point center, Point half, float radius) {
    const float qx = std::abs(p.x - center.x) - half.x + radius;
    const float qy = std::abs(p.y - center.y) - half.y + radius;
    return Length(std::max(qx, 0.0F), std::max(qy, 0.0F)) + std::min(std::max(qx, qy), 0.0F) - radius;
}

float Circle(Point p, Point center, float radius) { return Length(p.x - center.x, p.y - center.y) - radius; }

float Triangle(Point p, Point a, Point b, Point c) {
    const auto dot = [](Point u, Point v) { return u.x * v.x + u.y * v.y; };
    const Point e0{b.x - a.x, b.y - a.y}, e1{c.x - b.x, c.y - b.y}, e2{a.x - c.x, a.y - c.y};
    const Point v0{p.x - a.x, p.y - a.y}, v1{p.x - b.x, p.y - b.y}, v2{p.x - c.x, p.y - c.y};
    const auto project = [&](Point v, Point e) {
        const float t = std::clamp(dot(v, e) / dot(e, e), 0.0F, 1.0F);
        return Point{v.x - e.x * t, v.y - e.y * t};
    };
    const Point q0 = project(v0, e0), q1 = project(v1, e1), q2 = project(v2, e2);
    const float s = (e0.x * e2.y - e0.y * e2.x) > 0 ? 1.0F : -1.0F;
    const float d = std::min({dot(q0, q0), dot(q1, q1), dot(q2, q2)});
    const float side =
        std::min({s * (v0.x * e0.y - v0.y * e0.x), s * (v1.x * e1.y - v1.y * e1.x), s * (v2.x * e2.y - v2.y * e2.x)});
    return -std::sqrt(d) * (side > 0 ? 1.0F : -1.0F);
}

float Coverage(float distance) { return std::clamp(0.5F - distance, 0.0F, 1.0F); }

void Blend(Image& image, std::uint32_t x, std::uint32_t y, Color color, float coverage) {
    const float src = color.a * coverage;
    if (src <= 0.0F) return;
    std::uint8_t* px = &image.rgba[(std::size_t{y} * image.width + x) * 4];
    const float dst = static_cast<float>(px[3]) / 255.0F;
    const float out = src + dst * (1.0F - src);
    const auto mix = [&](std::uint8_t s, std::uint8_t d) {
        return static_cast<std::uint8_t>(
            std::lround((static_cast<float>(s) * src + static_cast<float>(d) * dst * (1.0F - src)) / out));
    };
    px[0] = mix(color.r, px[0]);
    px[1] = mix(color.g, px[1]);
    px[2] = mix(color.b, px[2]);
    px[3] = static_cast<std::uint8_t>(std::lround(out * 255.0F));
}

template <typename Distance>
void Fill(Image& image, Color color, float left, float top, float right, float bottom, Distance distance) {
    const auto x0 =
        static_cast<std::uint32_t>(std::clamp(std::floor(left) - 1.0F, 0.0F, static_cast<float>(image.width)));
    const auto y0 =
        static_cast<std::uint32_t>(std::clamp(std::floor(top) - 1.0F, 0.0F, static_cast<float>(image.height)));
    const auto x1 =
        static_cast<std::uint32_t>(std::clamp(std::ceil(right) + 1.0F, 0.0F, static_cast<float>(image.width)));
    const auto y1 =
        static_cast<std::uint32_t>(std::clamp(std::ceil(bottom) + 1.0F, 0.0F, static_cast<float>(image.height)));
    for (std::uint32_t y = y0; y < y1; ++y) {
        for (std::uint32_t x = x0; x < x1; ++x) {
            Blend(image, x, y, color,
                  Coverage(distance(Point{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F})));
        }
    }
}

Image Bubble(std::uint32_t width, std::uint32_t height, Color color) {
    Image image;
    image.width = width;
    image.height = height;
    image.rgba.assign(std::size_t{width} * height * 4, 0);
    const float w = static_cast<float>(width), h = static_cast<float>(height);
    Fill(image, color, 0, 0, w, h, [&](Point p) { return RoundBox(p, {w / 2, h / 2}, {w / 2, h / 2}, h / 2); });
    return image;
}

}

std::optional<std::filesystem::path> MatchFont(const std::string& pattern) {
    FcConfig* config = FcInitLoadConfigAndFonts();
    if (config == nullptr) return std::nullopt;
    std::optional<std::filesystem::path> found;
    FcPattern* wanted = FcNameParse(reinterpret_cast<const FcChar8*>(pattern.c_str()));
    if (wanted != nullptr) {
        FcConfigSubstitute(config, wanted, FcMatchPattern);
        FcDefaultSubstitute(wanted);
        FcResult result = FcResultNoMatch;
        if (FcPattern* match = FcFontMatch(config, wanted, &result)) {
            FcChar8* file = nullptr;
            if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch && file != nullptr) {
                found = std::filesystem::path(reinterpret_cast<const char*>(file));
            }
            FcPatternDestroy(match);
        }
        FcPatternDestroy(wanted);
    }
    FcConfigDestroy(config);
    return found;
}

FlaggedPlace SplitCountryFlag(const std::string& place) {
    const std::size_t comma = place.rfind(", ");
    const std::string code = comma == std::string::npos ? place : place.substr(comma + 2);
    if (code.size() != 2 || !std::ranges::all_of(code, [](char c) { return c >= 'A' && c <= 'Z'; })) return {place, {}};
    FlaggedPlace split{comma == std::string::npos ? std::string() : place.substr(0, comma), {}};
    // A flag is its code in regional indicator letters, which start at U+1F1E6.
    for (const char letter : code) {
        split.flag += "\xF0\x9F\x87";
        split.flag += static_cast<char>(0xA6 + (letter - 'A'));
    }
    return split;
}

Raster::Raster(std::filesystem::path font_folder, std::optional<std::filesystem::path> font_file)
    : font_folder_(std::move(font_folder)), font_file_(std::move(font_file)) {}

Raster::~Raster() {
    if (font_ != nullptr) TTF_CloseFont(font_);
    if (emoji_font_ != nullptr) TTF_CloseFont(emoji_font_);
    if (ttf_) TTF_Quit();
}

void Raster::Fail(const std::string& why) {
    if (!logged_) std::fprintf(stderr, "  [server-info] overlay text off: %s\n", why.c_str());
    logged_ = true;
}

bool Raster::Ready(float scale) {
    if (broken_) return false;
    if (font_ != nullptr && font_scale_ == scale) return true;
    if (failed_scale_ == scale) return false;
    if (!ttf_) {
        if (!TTF_Init()) {
            broken_ = true;
            Fail(std::string("SDL_ttf: ") + SDL_GetError());
            return false;
        }
        ttf_ = true;
    }
    if (!font_file_) {
        const std::filesystem::path bundled = font_folder_ / kBundledFont;
        if (!font_folder_.empty() && ::access(bundled.c_str(), R_OK) == 0) {
            font_file_ = bundled;
        } else {
            font_file_ = MatchFont("sans-serif:bold");
        }
        if (!font_file_) {
            broken_ = true;
            Fail("no bold sans-serif font found");
            return false;
        }
    }
    const float points = kFontPoints * scale;
    const bool opened = font_ != nullptr ? TTF_SetFontSize(font_, points)
                                         : (font_ = TTF_OpenFont(font_file_->c_str(), points)) != nullptr;
    if (!opened) {
        failed_scale_ = scale;
        logged_ = false;
        Fail(font_file_->string() + ": " + SDL_GetError());
        return false;
    }
    font_scale_ = scale;
    failed_scale_ = 0.0F;
    logged_ = false;
    glyphs_.clear();
    backgrounds_.clear();
    const std::optional<Mask> fps = Render(" fps");
    const std::optional<Mask> ms = Render(" ms");
    const Mask* nine = Glyph('9');
    if (!fps || !ms || nine == nullptr) {
        failed_scale_ = scale;
        font_scale_ = 0.0F;
        Fail(std::string("cannot draw text: ") + SDL_GetError());
        return false;
    }
    fps_unit_ = *fps;
    ms_unit_ = *ms;
    fps_slot_ = static_cast<float>(3 * nine->width + fps_unit_.width);
    ping_slot_ = static_cast<float>(3 * nine->width + ms_unit_.width);
    return true;
}

std::optional<Raster::Mask> Raster::Render(const std::string& text) {
    if (text.empty()) return Mask{};
    SDL_Surface* drawn = TTF_RenderText_Blended(font_, text.c_str(), text.size(), SDL_Color{255, 255, 255, 255});
    if (drawn == nullptr) return std::nullopt;
    SDL_Surface* rgba = SDL_ConvertSurface(drawn, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(drawn);
    if (rgba == nullptr) return std::nullopt;
    Mask mask;
    mask.width = static_cast<std::uint32_t>(rgba->w);
    mask.height = static_cast<std::uint32_t>(rgba->h);
    mask.alpha.resize(std::size_t{mask.width} * mask.height);
    const auto* pixels = static_cast<const std::uint8_t*>(rgba->pixels);
    for (std::uint32_t y = 0; y < mask.height; ++y) {
        for (std::uint32_t x = 0; x < mask.width; ++x) {
            mask.alpha[std::size_t{y} * mask.width + x] =
                pixels[std::size_t{y} * static_cast<std::size_t>(rgba->pitch) + x * 4 + 3];
        }
    }
    SDL_DestroySurface(rgba);
    return mask;
}

std::optional<Image> Raster::Flag(const std::string& emoji, float scale) {
    // Drawn large, unhinted and averaged down: hinting moves the font's color layers apart, which leaves gaps between
    // a flag's stripes.
    constexpr int kOversample = 4;
    const float points = kFlagPoints * scale * kOversample;
    const bool sized = emoji_font_ != nullptr
                           ? TTF_SetFontSize(emoji_font_, points)
                           : (emoji_font_ = TTF_OpenFont((font_folder_ / kEmojiFont).c_str(), points)) != nullptr;
    // Letters that make no flag stay two tiles, each as wide as a flag.
    int whole = 0, letter = 0;
    if (!sized || !TTF_GetStringSize(emoji_font_, emoji.c_str(), emoji.size(), &whole, nullptr) ||
        !TTF_GetStringSize(emoji_font_, emoji.c_str(), emoji.size() / 2, &letter, nullptr) || whole * 2 > letter * 3) {
        return std::nullopt;
    }
    TTF_SetFontHinting(emoji_font_, TTF_HINTING_NONE);
    SDL_Surface* drawn =
        TTF_RenderText_Blended(emoji_font_, emoji.c_str(), emoji.size(), SDL_Color{255, 255, 255, 255});
    if (drawn == nullptr) return std::nullopt;
    SDL_Surface* rgba = SDL_ConvertSurface(drawn, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(drawn);
    if (rgba == nullptr) return std::nullopt;
    const auto row = [&](int y) {
        return static_cast<const std::uint8_t*>(rgba->pixels) + std::ptrdiff_t{y} * rgba->pitch;
    };
    // Cut to what shows: the glyph's box is taller than the flag.
    int left = rgba->w, top = rgba->h, right = 0, bottom = 0;
    for (int y = 0; y < rgba->h; ++y) {
        for (int x = 0; x < rgba->w; ++x) {
            if (row(y)[x * 4 + 3] == 0) continue;
            left = std::min(left, x), right = std::max(right, x + 1);
            top = std::min(top, y), bottom = y + 1;
        }
    }
    std::optional<Image> flag;
    if (left < right) {
        const int width = (right - left + kOversample - 1) / kOversample;
        const int height = (bottom - top + kOversample - 1) / kOversample;
        flag.emplace(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
        for (int i = 0; i < width * height; ++i) {
            const int x0 = left + i % width * kOversample, y0 = top + i / width * kOversample;
            std::array<int, 4> sum{};
            for (int y = y0; y < std::min(y0 + kOversample, bottom); ++y) {
                for (int x = x0; x < std::min(x0 + kOversample, right); ++x) {
                    for (std::size_t c = 0; c < 4; ++c) sum[c] += (row(y) + x * 4)[c];
                }
            }
            // SDL_ttf's color glyphs come premultiplied.
            for (std::size_t c = 0; c < 3; ++c) {
                flag->rgba.push_back(static_cast<std::uint8_t>(sum[3] == 0 ? 0 : std::min(sum[c] * 255 / sum[3], 255)));
            }
            flag->rgba.push_back(static_cast<std::uint8_t>(sum[3] / (kOversample * kOversample)));
        }
    }
    SDL_DestroySurface(rgba);
    return flag;
}

const Raster::Mask* Raster::Glyph(char c) {
    if (const auto found = glyphs_.find(c); found != glyphs_.end()) return &found->second;
    std::optional<Mask> mask = Render(std::string(1, c));
    if (!mask) return nullptr;
    return &glyphs_.emplace(c, std::move(*mask)).first->second;
}

Raster::Mask Raster::Number(int value, const Mask& unit) {
    const std::string digits = value < 0 ? std::string("--") : std::to_string(std::min(value, 99999));
    std::vector<const Mask*> parts;
    std::uint32_t width = unit.width;
    std::uint32_t height = unit.height;
    for (const char c : digits) {
        const Mask* glyph = Glyph(c);
        if (glyph == nullptr) continue;
        parts.push_back(glyph);
        width += glyph->width;
        height = std::max(height, glyph->height);
    }
    parts.push_back(&unit);
    Mask out;
    out.width = width;
    out.height = height;
    out.alpha.assign(std::size_t{width} * height, 0);
    std::uint32_t at = 0;
    for (const Mask* part : parts) {
        for (std::uint32_t y = 0; y < part->height; ++y) {
            for (std::uint32_t x = 0; x < part->width; ++x) {
                std::uint8_t& dst = out.alpha[std::size_t{y} * width + at + x];
                dst = std::max(dst, part->alpha[std::size_t{y} * part->width + x]);
            }
        }
        at += part->width;
    }
    return out;
}

const Image& Raster::Background(std::uint32_t width, std::uint32_t height, float) {
    const auto key = std::pair{width, height};
    if (const auto found = backgrounds_.find(key); found != backgrounds_.end()) return found->second;
    if (backgrounds_.size() > 16) backgrounds_.clear();
    return backgrounds_.emplace(key, Bubble(width, height, kPanel)).first->second;
}

Image Raster::SolidBubble(std::uint32_t width, std::uint32_t height) {
    return Bubble(width, height, {kPanel.r, kPanel.g, kPanel.b, 1.0F});
}

namespace {

template <typename MaskT>
void DrawMask(Image& image, const MaskT& mask, float left, float mid, Color color, std::uint32_t clip_right) {
    const auto x0 = static_cast<std::int64_t>(std::lround(left));
    const auto y0 = static_cast<std::int64_t>(std::lround(mid - static_cast<float>(mask.height) / 2.0F));
    for (std::uint32_t y = 0; y < mask.height; ++y) {
        const std::int64_t py = y0 + y;
        if (py < 0 || py >= std::int64_t{image.height}) continue;
        for (std::uint32_t x = 0; x < mask.width; ++x) {
            const std::int64_t px = x0 + x;
            if (px < 0 || px >= std::int64_t{std::min(image.width, clip_right)}) continue;
            const std::uint8_t alpha = mask.alpha[std::size_t{y} * mask.width + x];
            if (alpha != 0) {
                Blend(image, static_cast<std::uint32_t>(px), static_cast<std::uint32_t>(py), color,
                      static_cast<float>(alpha) / 255.0F);
            }
        }
    }
}

}

namespace {

void DrawImage(Image& image, const Image& drawn, float left, float mid) {
    const auto x0 = static_cast<std::uint32_t>(std::lround(left));
    const auto y0 =
        static_cast<std::uint32_t>(std::max(std::lround(mid - static_cast<float>(drawn.height) / 2.0F), 0L));
    for (std::uint32_t y = 0; y < drawn.height && y0 + y < image.height; ++y) {
        for (std::uint32_t x = 0; x < drawn.width && x0 + x < image.width; ++x) {
            const std::uint8_t* px = &drawn.rgba[(std::size_t{y} * drawn.width + x) * 4];
            Blend(image, x0 + x, y0 + y, {px[0], px[1], px[2], 1.0F}, static_cast<float>(px[3]) / 255.0F);
        }
    }
}

}

std::optional<Image> Raster::Popup(const std::string& place, float scale, float text_room, bool flag) {
    if (place.empty() || !Ready(scale)) return std::nullopt;
    FlaggedPlace split = flag ? SplitCountryFlag(place) : FlaggedPlace{};
    const std::optional<Image> drawn_flag = split.flag.empty() ? std::nullopt : Flag(split.flag, scale);
    const std::optional<Mask> text = Render(drawn_flag ? split.name : place);
    if (!text) {
        Fail(std::string("cannot draw the place name: ") + SDL_GetError());
        return std::nullopt;
    }
    const float flag_px = drawn_flag ? static_cast<float>(drawn_flag->width) : 0.0F;
    const float gap = drawn_flag && text->width > 0 ? kFlagGap * scale : 0.0F;
    // A long name is cut, never the flag after it.
    const float text_px = std::clamp(text_room - gap - flag_px, 0.0F, static_cast<float>(text->width));
    const std::uint32_t height = BubbleHeight(scale);
    const std::uint32_t width = PopupWidth(text_px + gap + flag_px, scale);
    Image image = Background(width, height, scale);
    const float mid = static_cast<float>(height) / 2.0F;
    const float pin_x = (kPopupLeft + kPinBox / 2.0F) * scale;
    const Point head{pin_x, mid - kPinHeadRise * scale};
    const Point a{pin_x - kPinHalfWidth * scale, head.y + kPinShoulder * scale};
    const Point b{pin_x + kPinHalfWidth * scale, head.y + kPinShoulder * scale};
    const Point tip{pin_x, mid + kPinTipDrop * scale};
    Fill(image, kInk, pin_x - kPinRadius * scale, head.y - kPinRadius * scale, pin_x + kPinRadius * scale, tip.y,
         [&](Point p) {
             const float shape = std::min(Circle(p, head, kPinRadius * scale), Triangle(p, a, b, tip));
             return std::max(shape, -Circle(p, head, kPinHole * scale));
         });
    const float text_x = (kPopupLeft + kPinBox + kPinGap) * scale;
    DrawMask(image, *text, text_x, mid, kInk, static_cast<std::uint32_t>(std::lround(text_x + text_px)));
    if (drawn_flag) DrawImage(image, *drawn_flag, text_x + text_px + gap, mid);
    return image;
}

std::optional<Image> Raster::Hud(const HudReading& reading, float scale) {
    if ((!reading.fps && !reading.ping) || !Ready(scale)) return std::nullopt;
    const Mask fps = Number(reading.fps_value, fps_unit_);
    const Mask ping = Number(reading.ping_value, ms_unit_);
    const HudColumns columns = HudWidth(reading.fps, std::max(fps_slot_, static_cast<float>(fps.width)), reading.ping,
                                        std::max(ping_slot_, static_cast<float>(ping.width)), scale);
    const std::uint32_t height = BubbleHeight(scale);
    Image image = Background(columns.width, height, scale);
    const float mid = static_cast<float>(height) / 2.0F;
    float x = kHudPadding * scale;
    if (reading.fps) {
        DrawMask(image, fps, x + (columns.fps_slot - static_cast<float>(fps.width)) / 2.0F, mid, kInk, image.width);
        x += columns.fps_slot + kHudGroupGap * scale;
    }
    if (reading.ping) {
        const float start = x + (columns.ping_slot - static_cast<float>(ping.width)) / 2.0F;
        const int lit = reading.ping_value >= 0 ? LitBars(reading.rating) : 0;
        const Color on = RatingColor(reading.rating);
        for (std::size_t i = 0; i < kBarHeights.size(); ++i) {
            const float left = start + static_cast<float>(i) * kBarStep * scale;
            const float bottom = mid + kBarDrop * scale;
            const float bar_h = kBarHeights[i] * scale;
            const float bar_w = kBarWidth * scale;
            const Point center{left + bar_w / 2.0F, bottom - bar_h / 2.0F};
            Fill(image, static_cast<int>(i) < lit ? on : kBarOff, left, bottom - bar_h, left + bar_w, bottom,
                 [&](Point p) { return RoundBox(p, center, {bar_w / 2.0F, bar_h / 2.0F}, bar_w / 2.0F); });
        }
        DrawMask(image, ping, start + (kBarsWidth + kBarsGap) * scale, mid, kInk, image.width);
    }
    return image;
}

std::optional<EditBarImage> Raster::EditBar(const overlay::EditBarLook& look) {
    const float scale = QuantizeScale(look.scale);
    if (!Ready(scale)) return std::nullopt;
    const std::optional<Mask> text = Render(look.nothing_on ? "No overlays are on. Turn them on in Settings."
                                                            : "Drag to move. Hold Shift for a grid.");
    const std::optional<Mask> reset = Render("Reset"), done = Render("Done");
    if (!text || !reset || !done) return std::nullopt;
    const auto px = [&](float points) { return static_cast<std::uint32_t>(Scaled(points, scale)); };
    const std::uint32_t pad = px(kEditBarPadding), inner = px(kEditButtonPadding), high = px(kEditButtonHeight);
    EditBarImage bar;
    std::uint32_t x = pad + text->width + px(kEditTextGap);
    const auto button = [&](const Mask& label) {
        const overlay::Rect at{
            static_cast<std::int32_t>(x), static_cast<std::int32_t>(pad), label.width + 2 * inner, high};
        x += at.width;
        return at;
    };
    if (!look.nothing_on) {
        bar.reset = button(*reset);
        x += px(kEditButtonGap);
    }
    bar.done = button(*done);
    bar.image.width = x + pad;
    bar.image.height = high + 2 * pad;
    bar.image.rgba.assign(std::size_t{bar.image.width} * bar.image.height * 4, 0);
    const auto box = [&](const overlay::Rect& at, Color color, float radius) {
        const float left = static_cast<float>(at.x), top = static_cast<float>(at.y);
        const Point half{static_cast<float>(at.width) / 2.0F, static_cast<float>(at.height) / 2.0F};
        const Point center{left + half.x, top + half.y};
        Fill(bar.image, color, left, top, left + 2 * half.x, top + 2 * half.y,
             [&](Point p) { return RoundBox(p, center, half, radius * scale); });
    };
    const float mid = static_cast<float>(bar.image.height) / 2.0F;
    const auto label = [&](const Mask& mask, const overlay::Rect& at, Color color) {
        DrawMask(bar.image, mask, static_cast<float>(at.x) + static_cast<float>(inner), mid, color, bar.image.width);
    };
    box({0, 0, bar.image.width, bar.image.height}, kEditPanel, kEditBarRadius);
    DrawMask(bar.image, *text, static_cast<float>(pad), mid, kInk, bar.image.width);
    if (!look.nothing_on) {
        box(bar.reset, look.hot == overlay::BarButton::kReset ? kEditButtonHot : kEditButton, kEditButtonRadius);
        label(*reset, bar.reset, kInk);
    }
    box(bar.done, look.hot == overlay::BarButton::kDone ? kInk : kEditDone, kEditButtonRadius);
    label(*done, bar.done, kEditDoneInk);
    return bar;
}

std::optional<Image> Raster::CloseButton(const overlay::EditBarLook& look) {
    const float scale = QuantizeScale(look.scale);
    if (!Ready(scale)) return std::nullopt;
    const std::string name = SDL_GetScancodeName(static_cast<SDL_Scancode>(look.key));
    TTF_SetFontSize(font_, kCloseKeyPoints * scale);
    const std::optional<Mask> key = Render(name);
    TTF_SetFontSize(font_, kFontPoints * scale);
    if (!key) return std::nullopt;
    const auto px = [&](float points) { return static_cast<std::uint32_t>(Scaled(points, scale)); };
    const std::uint32_t round = px(kCloseSize), high = px(kCloseKeyHeight);
    const std::uint32_t wide = name.empty() ? 0 : std::max(high, key->width + 2 * px(kCloseKeyPadding));
    Image image;
    image.width = std::max(round, wide);
    // An odd difference would put one of the two half a pixel off the middle.
    image.width += (image.width - round) % 2;
    image.height = round + (name.empty() ? 0 : px(kCloseKeyGap) + high);
    image.rgba.assign(std::size_t{image.width} * image.height * 4, 0);

    const float edge = std::max(1.0F, scale);
    const auto pill = [&](Point center, Point half, Color color) {
        const auto shape = [&](Point p) { return RoundBox(p, center, half, half.y); };
        const float left = center.x - half.x, top = center.y - half.y;
        Fill(image, color, left, top, center.x + half.x, center.y + half.y, shape);
        Fill(image, kCloseEdge, left, top, center.x + half.x, center.y + half.y,
             [&](Point p) { return std::max(shape(p), -shape(p) - edge); });
    };
    const float radius = static_cast<float>(round) / 2.0F;
    const Point center{static_cast<float>(image.width) / 2.0F, radius};
    pill(center, {radius, radius}, look.hot == overlay::BarButton::kClose ? kCloseHot : kClose);
    const float arm = kCloseArm * scale, stroke = kCloseStroke * scale / 2.0F;
    Fill(image, kInk, center.x - arm, center.y - arm, center.x + arm, center.y + arm, [&](Point p) {
        const float dx = (p.x - center.x) * std::numbers::sqrt2_v<float> / 2.0F;
        const float dy = (p.y - center.y) * std::numbers::sqrt2_v<float> / 2.0F;
        const Point turned{dx + dy, dx - dy};
        return std::min(RoundBox(turned, {}, {arm, stroke}, stroke), RoundBox(turned, {}, {stroke, arm}, stroke));
    });
    if (!name.empty()) {
        const float half = static_cast<float>(high) / 2.0F, mid = static_cast<float>(image.height) - half;
        pill({center.x, mid}, {static_cast<float>(wide) / 2.0F, half}, kClose);
        DrawMask(image, *key, center.x - static_cast<float>(key->width) / 2.0F, mid, kInk, image.width);
    }
    return image;
}

}
