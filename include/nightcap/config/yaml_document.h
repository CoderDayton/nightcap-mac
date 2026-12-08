// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::config {

struct Edit {
    std::string key;
    std::optional<std::string> value;
};

using KnownKey = bool (*)(std::string_view path);

bool IsKnownConfigPath(std::string_view path);

struct YamlTree;

class YamlDocument {
public:
    static Result<YamlDocument> Parse(std::string text, KnownKey known = IsKnownConfigPath);

    const std::string& text() const { return text_; }

    Result<std::optional<std::string>> get(std::string_view key) const;
    Result<void> set(std::string_view key, std::string_view value);
    Result<void> unset(std::string_view key);
    Result<void> apply(std::span<const Edit> edits);

private:
    YamlDocument(std::string text, KnownKey known, std::shared_ptr<const YamlTree> tree);

    Result<void> apply_one(const Edit& edit);

    std::string text_;
    KnownKey known_;
    std::shared_ptr<const YamlTree> tree_;
};

struct TextEdit {
    std::string text;
    std::string error;

    explicit operator bool() const { return error.empty(); }
};

struct KeyValue {
    bool found = false;
    std::string value;
    std::string error;

    explicit operator bool() const { return error.empty(); }
};

KeyValue GetConfigValue(std::string_view text, std::string_view key);
TextEdit SetConfigString(std::string_view text, std::string_view key, std::string_view value);
TextEdit UnsetConfigValue(std::string_view text, std::string_view key);
TextEdit ApplyConfigEdits(std::string_view text, std::span<const Edit> edits);

std::string QuotedScalar(std::string_view value);

}
