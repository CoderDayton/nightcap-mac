// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/yaml_document.h"

namespace nightcap::config {

inline constexpr std::size_t kMaximumConfigBytes = 1024U * 1024U;

struct ConfigText {
    std::string text;
    std::string error;
    bool missing = false;

    explicit operator bool() const { return error.empty(); }
};

struct SaveResult {
    std::string error;
    bool changed_on_disk = false;

    explicit operator bool() const { return error.empty(); }
};

using BytesCheck = std::function<std::string(std::string_view bytes)>;

ConfigText ReadConfigText(const std::filesystem::path& file);
ConfigText ReadOptionalTextFile(const std::filesystem::path& file, std::size_t limit = kMaximumConfigBytes);

SaveResult SaveCheckedTextFile(const std::filesystem::path& file, std::string_view original, std::string_view text,
                               const BytesCheck& check, std::size_t limit = kMaximumConfigBytes);

std::string CheckConfigBytes(std::string_view original, std::string_view candidate);

SaveResult SaveConfigText(const std::filesystem::path& file, std::string_view original, std::string_view text);

std::vector<Edit> RetiredKeyEdits(std::string_view text);

inline constexpr int kSaveAttempts = 3;

TextEdit SaveConfigEdits(const std::filesystem::path& file, std::string_view original, std::span<const Edit> edits);

// One key, read and saved in one go. A failure is said in the log.
bool SaveSetting(const std::filesystem::path& file, std::string_view key, std::string value);

Result<bool> CreateFileOnce(const std::filesystem::path& file, std::string_view contents);

}
