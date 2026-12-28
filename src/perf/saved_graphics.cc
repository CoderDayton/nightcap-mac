// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/saved_graphics.h"

#include <charconv>

namespace nightcap::perf {
namespace {

std::optional<long long> LeadingNumber(std::string_view text) {
    long long value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end == text.data()) return std::nullopt;
    return value;
}

std::optional<std::string_view> Property(std::string_view xml, std::string_view type, std::string_view name) {
    const std::string open = "<" + std::string(type) + " name=\"" + std::string(name) + "\">";
    const std::size_t at = xml.find(open);
    if (at == std::string_view::npos) return std::nullopt;
    const std::size_t start = at + open.size();
    const std::size_t close = xml.find('<', start);
    if (close == std::string_view::npos) return std::nullopt;
    return xml.substr(start, close - start);
}

std::optional<long long> IntProperty(std::string_view xml, std::string_view name) {
    const std::optional<std::string_view> text = Property(xml, "int", name);
    if (!text) return std::nullopt;
    return LeadingNumber(*text);
}

std::optional<long long> TokenProperty(std::string_view xml, std::string_view name) {
    const std::optional<std::string_view> text = Property(xml, "token", name);
    if (!text) return IntProperty(xml, name);
    return LeadingNumber(*text);
}

std::string Shown(std::optional<long long> value) { return value ? std::to_string(*value) : "unknown"; }

}

SavedGraphics ParseSavedGraphics(std::string_view settings_xml) {
    SavedGraphics saved;
    saved.saved_quality = TokenProperty(settings_xml, "SavedQualityLevel");
    saved.graphics_quality = IntProperty(settings_xml, "GraphicsQualityLevel");
    saved.optimization_mode = TokenProperty(settings_xml, "GraphicsOptimizationMode");
    saved.frame_rate_cap = IntProperty(settings_xml, "FramerateCap");
    if (const std::optional<std::string_view> max = Property(settings_xml, "bool", "MaxQualityEnabled")) {
        if (*max == "true") saved.max_quality = true;
        if (*max == "false") saved.max_quality = false;
    }
    return saved;
}

std::optional<long long> FlagNumber(std::string_view client_settings_json, std::string_view name) {
    const std::string key = "\"" + std::string(name) + "\"";
    const std::size_t at = client_settings_json.find(key);
    if (at == std::string_view::npos) return std::nullopt;
    std::string_view rest = client_settings_json.substr(at + key.size());
    const auto skip_space = [&rest] {
        while (!rest.empty() &&
               (rest.front() == ' ' || rest.front() == '\t' || rest.front() == '\n' || rest.front() == '\r')) {
            rest.remove_prefix(1);
        }
    };
    skip_space();
    if (rest.empty() || rest.front() != ':') return std::nullopt;
    rest.remove_prefix(1);
    skip_space();
    if (!rest.empty() && rest.front() == '"') rest.remove_prefix(1);
    return LeadingNumber(rest);
}

std::string DescribeSavedGraphics(const SavedGraphics& saved, std::optional<long long> quality_override) {
    std::string line = "[quality] saved mode=";
    if (!saved.saved_quality) {
        line += "unknown";
    } else if (*saved.saved_quality == 0) {
        line += "automatic";
    } else {
        line += "manual level=" + std::to_string(*saved.saved_quality);
    }
    line += " graphics_quality_level=" + Shown(saved.graphics_quality);
    line += " optimization_mode=" + Shown(saved.optimization_mode);
    line += " max_quality=" + std::string(!saved.max_quality ? "unknown" : *saved.max_quality ? "on" : "off");
    if (quality_override) line += " fflag_override=" + std::to_string(*quality_override);
    return line;
}

}
