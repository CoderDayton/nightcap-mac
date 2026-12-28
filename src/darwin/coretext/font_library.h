// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::darwin::text {

struct FaceInfo {
    std::string family;
    std::string style;
    std::string postscript_name;
    std::string full_name;
    std::string path;
    int index = 0;
    double weight = 0;
    double width = 0;
    double slant = 0;
    bool italic = false;
    bool bold = false;
    bool monospace = false;
    bool color = false;
    std::vector<std::string> languages;
};

struct FaceMetrics {
    std::uint16_t units_per_em = 1000;
    std::int32_t ascent = 0, descent = 0, line_gap = 0;  // design units; descent > 0 below the baseline
    std::int32_t cap_height = 0, x_height = 0;
    std::int32_t underline_position = 0, underline_thickness = 0;
    double italic_angle = 0;
    std::int32_t x_min = 0, y_min = 0, x_max = 0, y_max = 0;
    std::uint32_t glyph_count = 0;
};

struct GlyphBox {
    double x = 0, y = 0, width = 0, height = 0;
};

struct OutlineSegment {
    enum Kind : std::uint8_t { kMove, kLine, kQuad, kCubic, kClose } kind;
    double x[3], y[3];
};

class Face;
using FaceRef = std::shared_ptr<Face>;

// Safe from any thread.
class Face {
public:
    const FaceInfo& info() const { return info_; }
    const FaceMetrics& metrics() const { return metrics_; }
    std::uint32_t glyph_for(char32_t code) const;
    std::int32_t advance(std::uint32_t glyph) const;
    GlyphBox bounds(std::uint32_t glyph) const;
    std::vector<OutlineSegment> outline(std::uint32_t glyph) const;  // design units, y up
    std::optional<std::vector<std::uint8_t>> table(std::uint32_t tag) const;

    struct Native;
    Face(FaceInfo info, std::unique_ptr<Native> native);
    ~Face();

private:
    FaceInfo info_;
    FaceMetrics metrics_;
    std::unique_ptr<Native> native_;
};

// The folder of fonts the app brings with it, read once before the first lookup; empty for none.
std::string app_fonts_folder();

const std::vector<std::string>& families();
std::vector<FaceInfo> faces_of(std::string_view family);
std::optional<FaceInfo> face_named(std::string_view name);
std::optional<FaceInfo> best_match(std::string_view family, bool bold = false, bool italic = false);
std::vector<FaceInfo> fallbacks(std::string_view family);

FaceRef open_face(const FaceInfo& info);
std::vector<FaceInfo> faces_in_file(const std::string& path);
std::vector<FaceRef> faces_in_data(std::vector<std::uint8_t> bytes);

// CoreText's -1..1 weights for usWeightClass 100..900; AppKit exports them as NSFontWeightUltraLight..Black.
inline constexpr double kWeightSteps[9] = {-0.8, -0.6, -0.4, 0.0, 0.23, 0.3, 0.4, 0.56, 0.62};
double weight_from_class(int weight_class);

}  // namespace nightcap::darwin::text
