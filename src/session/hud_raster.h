// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/overlay/editor.h"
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

struct EditBarImage {
    Image image;
    overlay::Rect reset;
    overlay::Rect done;
};

std::optional<std::filesystem::path> MatchFont(const std::string& pattern);

// "Ashburn, US" as "Ashburn" and the emoji of the US flag. A place that ends in no country code has no flag.
struct FlaggedPlace {
    std::string name;
    std::string flag;
};
FlaggedPlace SplitCountryFlag(const std::string& place);

class Raster {
public:
    explicit Raster(std::filesystem::path font_folder, std::optional<std::filesystem::path> font_file = std::nullopt);
    ~Raster();
    Raster(const Raster&) = delete;
    Raster& operator=(const Raster&) = delete;

    bool Ready(float scale);
    // With `flag`, the country's flag stands in for its code where Roblox's emoji font has one.
    std::optional<Image> Popup(const std::string& place, float scale, float text_room, bool flag = false);
    std::optional<Image> Hud(const HudReading& reading, float scale);
    std::optional<EditBarImage> EditBar(const overlay::EditBarLook& look);
    std::optional<Image> CloseButton(const overlay::EditBarLook& look);
    // The bubble the others are drawn on, with nothing showing through it.
    static Image SolidBubble(std::uint32_t width, std::uint32_t height);

private:
    struct Mask {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> alpha;
    };

    std::optional<Mask> Render(const std::string& text);
    std::optional<Image> Flag(const std::string& emoji, float scale);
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
    TTF_Font* emoji_font_ = nullptr;
    float failed_scale_ = 0.0F;
    std::map<char, Mask> glyphs_;
    Mask fps_unit_;
    Mask ms_unit_;
    float fps_slot_ = 0.0F;
    float ping_slot_ = 0.0F;
    std::map<std::pair<std::uint32_t, std::uint32_t>, Image> backgrounds_;
};

}
