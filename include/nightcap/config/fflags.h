// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace nightcap::config {

inline constexpr std::size_t kMaximumFflagsBytes = 1024U * 1024U;

struct FflagsFault {
    enum class Kind { kTooLarge, kSyntax, kNotAnObject, kEmptyName, kRepeated, kBadValue, kOutOfRange };
    Kind kind = Kind::kSyntax;
    std::size_t line = 0;
    std::size_t column = 0;
    std::string name;
    std::string reason;

    std::string message() const;
};

using FflagValues = std::map<std::string, std::string, std::less<>>;

std::expected<FflagValues, FflagsFault> ValidateFflags(std::string_view text);

bool PrefersOpenGl(const FflagValues& flags);

struct FflagsMergeResult {
    std::string json;
    std::size_t count = 0;
    std::string error;

    explicit operator bool() const { return error.empty(); }
};

FflagsMergeResult LoadAndMergeFflagsFile(const std::filesystem::path& file);

}
