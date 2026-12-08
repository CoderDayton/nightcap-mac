// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

#include "config/keys.h"
#include "nightcap/config/bootstrap.h"
#include "nightcap/config/load.h"
#include "nightcap/config/yaml_document.h"
#include "support/environment.h"

namespace nightcap::config {
namespace {

using test_support::MapEnvironment;

template <class T>
std::string Text(const T& value) {
    if constexpr (std::is_same_v<T, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_integral_v<T>) {
        return std::to_string(value);
    } else if constexpr (std::is_enum_v<T>) {
        return std::to_string(static_cast<int>(value));
    } else if constexpr (std::is_same_v<T, std::string>) {
        return value;
    } else if constexpr (std::is_same_v<T, FrameRateLimit>) {
        return FrameRateLimitName(value);
    } else {
        if (!value) return "<unset>";
        if constexpr (std::is_same_v<T, std::optional<std::string>>) {
            return "=" + *value;
        } else {
            return "=" + value->string();
        }
    }
}

std::map<std::string, std::string> Values(const Settings& settings) {
    std::map<std::string, std::string> values;
    keys::Visit(settings, [&](std::string_view path, std::string_view, const auto& field, auto) {
        values[std::string(path)] = Text(field);
    });
    return values;
}

std::vector<std::string> VisitedKeys() {
    std::vector<std::string> paths;
    const Settings settings;
    keys::Visit(settings,
                [&](std::string_view path, std::string_view, const auto&, auto) { paths.emplace_back(path); });
    return paths;
}

bool Clean(const LoadResult& loaded) { return loaded && loaded.ignored.empty(); }

std::string Lines(const std::string& text) { return std::to_string(std::ranges::count(text, '\n')); }

TEST(FirstRunTemplateTest, LoadsToExactlyTheDefaults) {
    const LoadResult loaded = LoadText(MapEnvironment(), DefaultConfigYaml());
    ASSERT_TRUE(Clean(loaded)) << loaded.error;
    EXPECT_EQ(Values(loaded.settings), Values(Settings()));
}

TEST(FirstRunTemplateTest, DocumentsEveryKeyInOrder) {
    std::vector<std::string> documented;
    for (const keys::KeyDoc& doc : keys::kKeyDocs) documented.emplace_back(doc.path);
    EXPECT_EQ(documented, VisitedKeys());
    const std::string text(DefaultConfigYaml());
    for (const keys::KeyDoc& doc : keys::kKeyDocs) {
        const std::string name(doc.path.substr(doc.path.rfind('.') + 1));
        EXPECT_NE(text.find(name + ": " + QuotedScalar(doc.value) + "\n"), std::string::npos) << doc.path;
    }
    EXPECT_NE(text.find("present_mode: auto"), std::string::npos);
    EXPECT_NE(text.find("mangohud: false"), std::string::npos);
    EXPECT_EQ(text.find("32 GiB"), std::string::npos);
    EXPECT_NE(text.find("8 GB"), std::string::npos);
}

TEST(FirstRunTemplateTest, SettingAnyKeyKeepsTheLineCountAndLoadsWithIt) {
    const std::string text(DefaultConfigYaml());
    for (const keys::KeyDoc& doc : keys::kKeyDocs) {
        const TextEdit edited = SetConfigString(text, doc.path, doc.value);
        ASSERT_TRUE(edited) << doc.path << ": " << edited.error;
        EXPECT_EQ(Lines(edited.text), Lines(text)) << doc.path << "\n" << edited.text;
        const LoadResult loaded = LoadText(MapEnvironment(), edited.text);
        if (doc.path.starts_with("network.proxy_")) continue;
        EXPECT_TRUE(Clean(loaded)) << doc.path << ": " << loaded.error;
        EXPECT_EQ(GetConfigValue(edited.text, doc.path).value, doc.value) << doc.path;
    }
}

TEST(FirstRunTemplateTest, ProseNeverReadsAsACommentedSetting) {
    const std::string text(DefaultConfigYaml());
    for (const keys::KeyDoc& doc : keys::kKeyDocs) {
        if (!doc.commented) continue;
        const TextEdit edited = SetConfigString(text, doc.path, "x");
        ASSERT_TRUE(edited) << doc.path;
        const TextEdit restored = UnsetConfigValue(edited.text, doc.path);
        ASSERT_TRUE(restored) << doc.path << ": " << restored.error;
        const TextEdit again = SetConfigString(restored.text, doc.path, "x");
        ASSERT_TRUE(again) << doc.path;
        EXPECT_EQ(again.text, edited.text) << doc.path;
    }
}

TEST(FirstRunTemplateTest, LoadsAfterEverySetAndUnsetWithAnyLineEnding) {
    const std::vector<std::pair<std::string, std::string>> changes = {
        {"graphics.vsync", "on"},
        {"graphics.frame_rate_limit", "144"},
        {"window.title", "My \"Game\""},
        {"overlay.fps", "true"},
        {"integrations.discord_rpc.text.playing", "In {place_name}"},
        {"integrations.discord_rpc.join.button_label", "Join"},
        {"performance.memory_limit_mb", "3072"}};
    for (const std::string_view eol : {"\n", "\r\n"}) {
        std::string text(DefaultConfigYaml());
        if (eol != "\n") {
            std::string converted;
            for (char c : text) converted += c == '\n' ? std::string(eol) : std::string(1, c);
            text = converted;
        }
        for (const auto& [key, value] : changes) {
            for (int round = 0; round < 2; ++round) {
                const TextEdit set = SetConfigString(text, key, value);
                ASSERT_TRUE(set) << key << ": " << set.error;
                EXPECT_TRUE(Clean(LoadText(MapEnvironment(), set.text))) << key;
                const TextEdit unset = UnsetConfigValue(set.text, key);
                ASSERT_TRUE(unset) << key << ": " << unset.error;
                EXPECT_TRUE(Clean(LoadText(MapEnvironment(), unset.text))) << key;
                text = round == 0 ? unset.text : set.text;
            }
        }
    }
}

}
}
