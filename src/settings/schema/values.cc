// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

#include "nightcap/settings/schema.h"

namespace nightcap::settings {
namespace {

std::optional<std::int64_t> WholeNumber(std::string_view text) {
    std::int64_t parsed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (error != std::errc() || end != text.data() + text.size()) return std::nullopt;
    return parsed;
}

bool IsOn(std::string_view key, const ValueLookup& stored) {
    const Setting* setting = FindSetting(key);
    if (setting == nullptr || setting->control != Control::kToggle) return true;
    const Value value = EffectiveValue(*setting, stored(key));
    return std::holds_alternative<bool>(value) && std::get<bool>(value);
}

bool IsSet(const Value& value) {
    if (std::holds_alternative<std::monostate>(value)) return false;
    if (const auto* text = std::get_if<std::string>(&value)) return !text->empty();
    if (const auto* path = std::get_if<std::filesystem::path>(&value)) return !path->empty();
    return true;
}

std::string Text(const Value& value) {
    if (const auto* text = std::get_if<std::string>(&value)) return *text;
    if (const auto* path = std::get_if<std::filesystem::path>(&value)) return path->string();
    if (const auto* rate = std::get_if<config::FrameRateLimit>(&value)) return config::FrameRateLimitName(*rate);
    return {};
}

bool Equals(const Check& check, const ValueLookup& stored) {
    const std::string text = Text(stored(check.key));
    if (const Setting* setting = FindSetting(check.key); setting != nullptr && setting->control == Control::kChoice) {
        if (const auto choice = CanonicalChoice(*setting, text)) return *choice == check.value;
    }
    return text == check.value;
}

bool Passes(const Check& check, const ValueLookup& stored) {
    switch (check.test) {
    case Test::kOn: return IsOn(check.key, stored);
    case Test::kOff: return !IsOn(check.key, stored);
    case Test::kSet: return IsSet(stored(check.key));
    case Test::kEqual: return Equals(check, stored);
    case Test::kNotEqual: return !Equals(check, stored);
    }
    return true;
}

}

std::optional<std::string_view> CanonicalChoice(const Setting& setting, std::string_view value) {
    std::string_view chosen = value;
    if (chosen.empty()) {
        if (const auto* fallback = std::get_if<std::string>(&setting.default_value)) chosen = *fallback;
    }
    const auto alias = std::ranges::find(setting.aliases, chosen, &Alias::spelling);
    if (alias != setting.aliases.end()) chosen = alias->value;
    const auto found = std::ranges::find(setting.choices, chosen, &Choice::value);
    if (found == setting.choices.end()) return std::nullopt;
    return found->value;
}

Value ParseValue(const Setting& setting, std::optional<std::string_view> text) {
    if (!text) return std::monostate{};
    switch (setting.control) {
    case Control::kToggle:
        if (*text == "true") return true;
        if (*text == "false") return false;
        break;
    case Control::kNumber:
    case Control::kSlider:
        if (const auto number = WholeNumber(*text)) return *number;
        break;
    case Control::kFrameRate:
        if (const auto rate = config::ParseFrameRateLimit(*text)) return *rate;
        break;
    case Control::kFile:
    case Control::kPicture:
        if (!text->empty()) return std::filesystem::path(*text);
        break;
    default: break;
    }
    return std::string(*text);
}

std::optional<std::string> FormatValue(const Setting& setting, const Value& value) {
    if (const auto* flag = std::get_if<bool>(&value)) return std::string(*flag ? "true" : "false");
    if (const auto* number = std::get_if<std::int64_t>(&value)) return std::to_string(*number);
    if (const auto* real = std::get_if<double>(&value)) return std::to_string(NumberValue(setting, *real));
    if (const auto* text = std::get_if<std::string>(&value)) {
        if (text->empty() && (setting.control == Control::kChoice || setting.control == Control::kDevice ||
                              setting.control == Control::kChoiceOrFile)) {
            return std::nullopt;
        }
        return *text;
    }
    if (const auto* path = std::get_if<std::filesystem::path>(&value)) return path->string();
    if (const auto* rate = std::get_if<FrameRate>(&value)) {
        if (rate->mode == FrameRate::Mode::kUnmanaged) return std::nullopt;
        return config::FrameRateLimitName(*rate);
    }
    return std::nullopt;
}

Value EffectiveValue(const Setting& setting, const Value& stored) {
    if (!std::holds_alternative<std::monostate>(stored)) return stored;
    if (std::holds_alternative<std::monostate>(setting.default_value) && setting.control == Control::kFrameRate) {
        return FrameRate{};
    }
    return setting.default_value;
}

std::int64_t NumberValue(const Setting& setting, double requested) {
    if (!std::isfinite(requested)) return setting.minimum;
    if (setting.floor > 0 && std::round(requested) <= 0.0) return 0;
    const std::int64_t least = setting.floor > 0 ? setting.floor : setting.minimum;
    const double clamped =
        std::clamp(std::round(requested), static_cast<double>(least), static_cast<double>(setting.maximum));
    if (clamped >= static_cast<double>(setting.maximum)) return setting.maximum;
    return static_cast<std::int64_t>(clamped);
}

bool SameValue(const Setting& setting, const Value& a, const Value& b) {
    const Value left = EffectiveValue(setting, a);
    const Value right = EffectiveValue(setting, b);
    if (setting.control == Control::kChoice || setting.control == Control::kDevice) {
        const std::string l = Text(left);
        const std::string r = Text(right);
        const auto lc = CanonicalChoice(setting, l);
        const auto rc = CanonicalChoice(setting, r);
        if (lc && rc) return *lc == *rc;
        return l == r && !lc && !rc;
    }
    return left == right;
}

bool IsRequired(const Setting& setting, const ValueLookup& stored) {
    return std::ranges::any_of(setting.required_when_any, [&](const Check& check) { return Passes(check, stored); });
}

std::int64_t ShownNumber(const Setting& setting, std::int64_t number, bool required) {
    if (number <= 0) return required ? setting.required_value : 0;
    return std::max(number, setting.floor);
}

bool IsActive(const Setting& setting, const ValueLookup& stored) {
    if (!setting.active_when_any.empty() &&
        std::ranges::none_of(setting.active_when_any, [&](const Check& check) { return Passes(check, stored); })) {
        return false;
    }
    if (!std::ranges::all_of(setting.active_when_all, [&](const Check& check) { return Passes(check, stored); })) {
        return false;
    }
    const std::string_view key = setting.key;
    for (std::size_t dot = key.find('.'); dot != std::string_view::npos; dot = key.find('.', dot + 1)) {
        const std::string block = std::string(key.substr(0, dot)) + ".enabled";
        if (block != key && !IsOn(block, stored)) return false;
    }
    return true;
}

}
