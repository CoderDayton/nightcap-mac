// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "nightcap/config/load.h"
#include "nightcap/settings/config_editor.h"
#include "support/environment.h"
#include "support/scratch.h"

namespace nightcap::settings::testing {

class EditorTest : public ::testing::Test {
protected:
    std::filesystem::path file() const { return scratch_.path() / "nightcap" / "config.yaml"; }

    ConfigEditor& Open(std::string_view initial = {}, std::vector<ConfigValidator> validators = {}) {
        if (!initial.empty()) test_support::WriteFile(file(), initial);
        Result<ConfigEditor> opened = ConfigEditor::Open({file(), {}, std::move(validators), 100});
        if (!opened) ADD_FAILURE() << opened.error().message;
        editor_.emplace(std::move(*opened));
        return *editor_;
    }

    ConfigEditor& editor() { return *editor_; }

    std::string Disk() const { return test_support::ReadFile(file()); }
    void HandEdit(std::string_view text) const { test_support::WriteFile(file(), text); }

    config::Settings Loaded() const {
        const config::LoadResult loaded = config::Load(test_support::MapEnvironment(), file());
        EXPECT_TRUE(loaded) << loaded.error;
        return loaded.settings;
    }

    void Put(std::string_view key, const Value& value) {
        const Result<ChangeSet> set = editor().Set(key, value);
        ASSERT_TRUE(set.has_value()) << key << ": " << set.error().message;
    }

    test_support::ScratchDir scratch_;
    std::optional<ConfigEditor> editor_;
};

inline bool Contains(const std::vector<std::string>& keys, std::string_view key) {
    for (const std::string& k : keys) {
        if (k == key) return true;
    }
    return false;
}

}
