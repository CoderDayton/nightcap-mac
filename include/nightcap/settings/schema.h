// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "nightcap/config/settings.h"

namespace nightcap::settings {

using FrameRate = config::FrameRateLimit;

inline constexpr int kDefaultCustomFrameRate = 120;

using Value = std::variant<std::monostate, bool, std::int64_t, double, std::string, FrameRate, std::filesystem::path>;

// kChoiceOrFile stores one of `choices`, or a file path when the last choice
// ("custom") is picked.
enum class Control {
    kToggle,
    kChoice,
    kFrameRate,
    kNumber,
    // A whole number in a short range, dragged instead of typed. With `choices`,
    // numbered presets plus "custom", which shows the slider.
    kSlider,
    kText,
    kSecret,
    kFile,
    // A file that is a picture: chosen from a dialog and shown by name and thumbnail, not typed.
    kPicture,
    kChoiceOrFile,
    kDevice,
    kHostPort,
    kAction
};

inline constexpr std::string_view kCustomChoice = "custom";

enum class Action {
    kNone,
    kOpenConfigFolder,
    kClearCache,
};

enum class Applies { kRestart, kLive };

struct Choice {
    std::string_view value;
    std::string_view label;
};

struct Alias {
    std::string_view spelling;
    std::string_view value;
};

enum class Test { kOn, kOff, kSet, kEqual, kNotEqual };

struct Check {
    std::string_view key;
    Test test = Test::kOn;
    std::string_view value;
};

struct Setting {
    std::string_view key{};
    Control control = Control::kAction;
    std::string_view label{};
    std::string_view help{};
    // Advice shown behind a "?" next to the label, such as the values to start from.
    std::string_view tip{};
    std::span<const Choice> choices{};
    std::span<const Alias> aliases{};
    std::int64_t minimum = 0;
    std::int64_t maximum = 0;
    std::int64_t step = 1;
    Value default_value{};
    Applies applies = Applies::kRestart;
    Action action = Action::kNone;
    std::span<const Check> active_when_any{};
    // Every one must pass as well.
    std::span<const Check> active_when_all{};
    std::string_view inactive_reason{};
    // A number whose 0 means off: the least it can be while on. While any of
    // `required_when_any` passes it cannot be off, and shows `required_value` for 0.
    std::int64_t floor = 0;
    std::span<const Check> required_when_any{};
    std::int64_t required_value = 0;
    std::span<const std::string_view> parts{};
    std::span<const std::string_view> unset_with{};
    std::string_view companion{};
    bool unset_writes_empty = false;
    std::string_view legacy_key{};
    // How `legacy_key`'s values read as this setting's, while this one is unset; a value not listed reads as
    // unset. Without it, "notice" or "always" reads as true and anything else as false.
    std::span<const Alias> legacy_values{};
    // A file setting's picker filter, as Qt writes one: "Pictures (*.png *.jpg)". Empty offers every file.
    std::string_view file_filter{};

    bool stores_value() const { return control != Control::kAction; }
};

using ValueLookup = std::function<Value(std::string_view key)>;

std::span<const Setting> Catalogue();

const Setting* FindSetting(std::string_view key);

std::optional<std::string_view> CanonicalChoice(const Setting& setting, std::string_view value);

Value ParseValue(const Setting& setting, std::optional<std::string_view> text);

std::optional<std::string> FormatValue(const Setting& setting, const Value& value);

Value EffectiveValue(const Setting& setting, const Value& stored);

std::int64_t NumberValue(const Setting& setting, double requested);

bool SameValue(const Setting& setting, const Value& a, const Value& b);

bool IsActive(const Setting& setting, const ValueLookup& stored);

bool IsRequired(const Setting& setting, const ValueLookup& stored);

std::int64_t ShownNumber(const Setting& setting, std::int64_t number, bool required);

}
