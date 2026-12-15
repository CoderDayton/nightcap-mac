// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::config {

enum class KeyKind {
    kFlag,
    kWhole,
    kText,
    kNonEmpty,
    kAbsolutePath,
    kSnowflake,
    kColor,
    kVerbatim,
    kFrameRate,
    kNames
};

struct KeyInfo {
    std::string_view path;
    std::string_view variable;
    KeyKind kind = KeyKind::kVerbatim;
    std::int64_t minimum = 0;
    std::int64_t maximum = 0;
    std::size_t max_bytes = 0;
    bool may_be_empty = true;
    std::vector<std::string_view> names;
    std::optional<std::string_view> default_text;
};

std::span<const KeyInfo> ConfigKeys();

const KeyInfo* FindConfigKey(std::string_view path);

std::optional<std::string> ConfigValueRefusal(std::string_view path, std::string_view value);

}
