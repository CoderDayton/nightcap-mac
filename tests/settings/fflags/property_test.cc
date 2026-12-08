// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <random>

#include "nightcap/settings/fflags/editor.h"
#include "nightcap/settings/fflags/preset.h"
#include "settings/fflags/editor/presets_file.h"
#include "support/scratch.h"

namespace nightcap::settings {
namespace {

using test_support::ReadFile;

TEST(FFlagsCrashTest, AKillAtAnyStepOfACommitLeavesTheOldPairOrTheNewPair) {
    const runtime::CommitStep steps[] = {runtime::CommitStep::kJournalWritten, runtime::CommitStep::kStaged,
                                         runtime::CommitStep::kMovedAside,     runtime::CommitStep::kCommitted,
                                         runtime::CommitStep::kInstalled,      runtime::CommitStep::kCleanedUp};
    for (const runtime::CommitStep step : steps) {
        for (std::size_t index = 0; index < 2; ++index) {
            test_support::ScratchDir scratch;
            const FFlagsFiles files = FFlagsFiles::In(scratch.path());
            Result<FFlagsEditor> editor = FFlagsEditor::Open(files);
            ASSERT_TRUE(editor.has_value());
            ASSERT_TRUE(editor->SetFlag("My setup", "FFlagOld", true));
            ASSERT_TRUE(editor->Save().has_value());
            const std::pair<std::string, std::string> before{ReadFile(files.fflags), ReadFile(files.presets)};
            ASSERT_TRUE(editor->SetFlag("My setup", "FFlagNew", std::int64_t{2}));
            bool fired = false;
            (void)editor->Save({}, [&](runtime::CommitStep at, std::size_t i) {
                fired = fired || (at == step && i == index);
                return at == step && i == index;
            });
            if (!fired) continue;
            Result<FFlagsEditor> reopened = FFlagsEditor::Open(files);
            ASSERT_TRUE(reopened.has_value()) << reopened.error().message;
            const std::pair<std::string, std::string> after{ReadFile(files.fflags), ReadFile(files.presets)};
            const bool forward = step >= runtime::CommitStep::kCommitted;
            if (forward) {
                EXPECT_NE(after.first.find("FFlagNew"), std::string::npos);
                EXPECT_NE(after.second.find("FFlagNew"), std::string::npos);
            } else {
                EXPECT_EQ(after, before) << static_cast<int>(step);
            }
            EXPECT_EQ(reopened->opened(), FFlagsOpened::kAsSaved) << static_cast<int>(step);
            EXPECT_FALSE(std::filesystem::exists(files.journal));
        }
    }
}

TEST(FFlagsPropertyTest, ReconcileNeverLosesAnOnFlagWithoutARemoval) {
    std::mt19937 random(7);
    for (int round = 0; round < 300; ++round) {
        PresetState state;
        const int presets = 1 + static_cast<int>(random() % 3);
        for (int p = 0; p < presets; ++p) {
            Preset preset{"P" + std::to_string(p), {}};
            for (int f = 0; f < 6; ++f) {
                if (random() % 2)
                    preset.flags.push_back({"F" + std::to_string(f), std::int64_t(random() % 3), random() % 3 != 0});
            }
            state.presets.push_back(std::move(preset));
        }
        state.active = random() % 4 == 0 ? "gone" : "P" + std::to_string(random() % static_cast<unsigned>(presets));
        std::vector<PresetFlag> file;
        for (int f = 0; f < 8; ++f) {
            if (random() % 2) file.push_back({"F" + std::to_string(f), std::int64_t(random() % 3), true});
        }
        const PresetState before = state;
        fflags_internal::Reconcile(state, file);
        const Preset* active = state.Find(state.active);
        ASSERT_NE(active, nullptr);
        if (const Preset* was = before.Find(state.active)) {
            for (const PresetFlag& flag : was->flags) {
                EXPECT_NE(std::ranges::find(active->flags, flag.name, &PresetFlag::name), active->flags.end())
                    << flag.name;
            }
        }
        for (const PresetFlag& flag : file) {
            const auto held = std::ranges::find(active->flags, flag.name, &PresetFlag::name);
            ASSERT_NE(held, active->flags.end());
            EXPECT_TRUE(held->on);
            EXPECT_EQ(held->value, flag.value);
        }
        EXPECT_TRUE(fflags_internal::HoldsFlags(*active, file));
        for (const Preset& other : before.presets) {
            if (other.name != state.active) {
                EXPECT_EQ(*state.Find(other.name), other);
            }
        }
    }
}

std::pair<std::size_t, std::size_t> ReferencePosition(const std::string& text) {
    std::size_t byte = 0;
    try {
        const nlohmann::json parsed = nlohmann::json::parse(text, nullptr, true, true);
        return {0, parsed.size()};
    } catch (const nlohmann::json::parse_error& error) {
        byte = error.byte;
    }
    std::size_t line = 1;
    std::size_t column = 1;
    for (std::size_t i = 0; i + 1 < byte && i < text.size(); ++i) {
        if (text[i] == '\n' || (text[i] == '\r' && (i + 1 == text.size() || text[i + 1] != '\n'))) {
            ++line;
            column = 1;
        } else if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
            ++column;
        }
    }
    return {line, column};
}

TEST(FFlagsPropertyTest, AJsonFaultIsWhereAReferenceParserStops) {
    const std::string base = "{\r\n  \"FFlagÄ\": true,\n  // c\n  \"DFInt\": 12,\r  \"S\": \"ü\"\n}\n";
    const std::string noise[] = {"x", "}", "{", ",", "\"", "\n", "\r\n", "é", ":", "/", "1."};
    std::mt19937 random(11);
    int faults = 0;
    for (int round = 0; round < 400; ++round) {
        std::string text = base;
        const std::size_t at = random() % (text.size() + 1);
        if (random() % 2) {
            text.insert(at, noise[random() % std::size(noise)]);
        } else if (at < text.size()) {
            text.erase(at, 1);
        }
        const auto reference = ReferencePosition(text);
        const auto checked = config::ValidateFflags(text);
        if (reference.first == 0 ||
            (checked.has_value() || checked.error().kind != config::FflagsFault::Kind::kSyntax)) {
            continue;
        }
        ++faults;
        EXPECT_EQ(checked.error().line, reference.first) << text;
        EXPECT_EQ(checked.error().column, reference.second) << text;
    }
    EXPECT_GT(faults, 50);
}

}
}
