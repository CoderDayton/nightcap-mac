// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/session/hud_layout.h"
#include "nightcap/session/ping.h"

struct TTF_Font;

namespace nightcap::session::hud {

struct Image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

struct HudReading {
    bool fps = false;
    int fps_value = -1;
    bool ping = false;
    int ping_value = -1;
    PingRating rating = PingRating::kGood;
    friend bool operator==(const HudReading&, const HudReading&) = default;
};

std::optional<std::filesystem::path> MatchFont(const std::string& pattern);

class Raster {
public:
    explicit Raster(std::filesystem::path font_folder, std::optional<std::filesystem::path> font_file = std::nullopt);
    ~Raster();
    Raster(const Raster&) = delete;
    Raster& operator=(const Raster&) = delete;

    bool Ready(float scale);
    std::optional<Image> Popup(const std::string& place, float scale, float text_room);
    std::optional<Image> Hud(const HudReading& reading, float scale);

private:
    struct Mask {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> alpha;
    };

    std::optional<Mask> Render(const std::string& text);
    const Mask* Glyph(char c);
    Mask Number(int value, const Mask& unit);
    const Image& Background(std::uint32_t width, std::uint32_t height, float scale);
    void Fail(const std::string& why);

    std::filesystem::path font_folder_;
    std::optional<std::filesystem::path> font_file_;
    bool ttf_ = false;
    bool broken_ = false;
    bool logged_ = false;
    TTF_Font* font_ = nullptr;
    float font_scale_ = 0.0F;
    float failed_scale_ = 0.0F;
    std::map<char, Mask> glyphs_;
    Mask fps_unit_;
    Mask ms_unit_;
    float fps_slot_ = 0.0F;
    float ping_slot_ = 0.0F;
    std::map<std::pair<std::uint32_t, std::uint32_t>, Image> backgrounds_;
};

}
