// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <sys/stat.h>

#include "nightcap/settings/fflags/editor.h"
#include "support/scratch.h"

namespace nightcap::settings {
namespace {

using test_support::ReadFile;
using test_support::WriteFile;

class FFlagsEditorTest : public ::testing::Test {
protected:
    FFlagsFiles files() const { return FFlagsFiles::In(scratch_.path()); }
    FFlagsEditor Open(const runtime::CommitFault& fault = {}) {
        Result<FFlagsEditor> opened = FFlagsEditor::Open(files(), fault);
        if (!opened) ADD_FAILURE() << opened.error().message;
        return std::move(*opened);
    }
    std::string Flags() const { return ReadFile(files().fflags); }

    test_support::ScratchDir scratch_;
};

TEST_F(FFlagsEditorTest, NoFilesOpensAnEmptySetupAndWritesNothing) {
    FFlagsEditor editor = Open();
    EXPECT_EQ(editor.staged().active, "My setup");
    EXPECT_EQ(editor.Text(), "{\n}\n");
    EXPECT_FALSE(std::filesystem::exists(files().fflags));
    EXPECT_FALSE(editor.IsDirty());
}

TEST_F(FFlagsEditorTest, StagedChangesAreCountedAndCanBeDiscarded) {
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.SetFlag("My setup", "FIntOne", std::int64_t{1}));
    ASSERT_TRUE(editor.SetFlag("My setup", "FIntTwo", std::int64_t{2}));
    ASSERT_EQ(editor.Save().value(), runtime::CommitOutcome::kCommitted);
    EXPECT_EQ(editor.ChangeCount(), 0U);
    EXPECT_EQ(editor.saved(), editor.staged());

    ASSERT_TRUE(editor.SetOn("My setup", "FIntOne", false));
    ASSERT_TRUE(editor.RemoveRow("My setup", "FIntTwo"));
    ASSERT_TRUE(editor.SetFlag("My setup", "FIntThree", std::int64_t{3}));
    EXPECT_EQ(editor.ChangeCount(), 3U);
    ASSERT_TRUE(editor.Create("Other"));
    ASSERT_TRUE(editor.Switch("Other"));
    EXPECT_EQ(editor.ChangeCount(), 5U);

    const std::string before = Flags();
    editor.Discard();
    EXPECT_FALSE(editor.IsDirty());
    EXPECT_EQ(editor.ChangeCount(), 0U);
    EXPECT_EQ(editor.staged().active, "My setup");
    EXPECT_EQ(editor.Rows("My setup").size(), 2U);
    EXPECT_EQ(Flags(), before);

    ASSERT_TRUE(editor.ApplyText(editor.Text() + "\n"));
    EXPECT_EQ(editor.ChangeCount(), 1U);
    editor.Discard();
    EXPECT_EQ(editor.ChangeCount(), 0U);
}

TEST_F(FFlagsEditorTest, AnEditFromOutsideIsNoticedAndItsOwnSaveIsNot) {
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.SetFlag("My setup", "FIntOne", std::int64_t{1}));
    EXPECT_FALSE(editor.ChangedOnDisk().value());
    ASSERT_EQ(editor.Save().value(), runtime::CommitOutcome::kCommitted);
    EXPECT_FALSE(editor.ChangedOnDisk().value());
    WriteFile(files().fflags, "{\n  \"FIntOne\": 2\n}\n");
    EXPECT_TRUE(editor.ChangedOnDisk().value());
}

TEST_F(FFlagsEditorTest, FirstOpenMakesMySetupFromFFlags) {
    WriteFile(files().fflags, "{\n  // mine\n  \"FFlagA\": true, \"DFIntB\": 3\n}\n");
    FFlagsEditor editor = Open();
    EXPECT_EQ(editor.opened(), FFlagsOpened::kTookInHandEdit);
    ASSERT_EQ(editor.staged().presets.size(), 1U);
    EXPECT_EQ(editor.staged().presets[0].flags.size(), 2U);
    EXPECT_EQ(Flags(), "{\n  // mine\n  \"FFlagA\": true, \"DFIntB\": 3\n}\n");
    EXPECT_TRUE(std::filesystem::exists(files().presets));
    EXPECT_EQ(Open().opened(), FFlagsOpened::kAsSaved);
}

TEST_F(FFlagsEditorTest, SavingWritesBothFilesPrivatelyAndKeepsOffFlags) {
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.AddCatalogFlag("My setup", "FFlagDebugSkyGray"));
    ASSERT_TRUE(editor.SetFlag("My setup", "FIntOther", std::int64_t{5}));
    ASSERT_TRUE(editor.SetOn("My setup", "FIntOther", false));
    EXPECT_TRUE(editor.IsDirty());
    ASSERT_EQ(editor.Save().value(), runtime::CommitOutcome::kCommitted);
    EXPECT_FALSE(editor.IsDirty());
    EXPECT_EQ(Flags(), "{\n  \"FFlagDebugSkyGray\": true\n}\n");
    struct stat info{};
    ASSERT_EQ(::stat(files().fflags.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600U);
    FFlagsEditor again = Open();
    EXPECT_EQ(again.opened(), FFlagsOpened::kAsSaved);
    EXPECT_EQ(again.Rows("My setup").size(), 2U);
    EXPECT_FALSE(again.Rows("My setup")[1].on);
}

TEST_F(FFlagsEditorTest, AHandEditTurnsMissingFlagsOffInsteadOfDroppingThem) {
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.SetFlag("My setup", "FFlagKeep", true));
    ASSERT_TRUE(editor.SetFlag("My setup", "FFlagGone", true));
    ASSERT_TRUE(editor.Save());
    WriteFile(files().fflags, "{\"FFlagKeep\": false, \"FFlagNew\": 1}");
    FFlagsEditor reopened = Open();
    EXPECT_EQ(reopened.opened(), FFlagsOpened::kTookInHandEdit);
    const Preset& preset = reopened.staged().presets[0];
    ASSERT_EQ(preset.flags.size(), 3U);
    EXPECT_EQ(preset.flags[0].value, FlagValue(false));
    EXPECT_FALSE(preset.flags[1].on);
    EXPECT_EQ(preset.flags[2].name, "FFlagNew");
}

TEST_F(FFlagsEditorTest, AMissingFFlagsFileIsMadeAgainFromTheActivePreset) {
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.SetFlag("My setup", "FFlagA", true));
    ASSERT_TRUE(editor.Save());
    std::filesystem::remove(files().fflags);
    FFlagsEditor reopened = Open();
    EXPECT_EQ(reopened.opened(), FFlagsOpened::kRegenerated);
    EXPECT_EQ(Flags(), "{\n  \"FFlagA\": true\n}\n");
    EXPECT_EQ(reopened.staged().presets[0].flags.size(), 1U);
}

TEST_F(FFlagsEditorTest, FFlagsThatAreNotFlagsOpenForTextEditingOnly) {
    WriteFile(files().fflags, "[1, 2]");
    FFlagsEditor editor = Open();
    EXPECT_EQ(editor.opened(), FFlagsOpened::kNotFlags);
    ASSERT_TRUE(editor.text_fault().has_value());
    EXPECT_FALSE(editor.Save().has_value());
    EXPECT_EQ(editor.Text(), "[1, 2]");
    ASSERT_TRUE(editor.ApplyText("{\"FFlagA\": true}").has_value());
    ASSERT_TRUE(editor.Save().has_value());
    EXPECT_EQ(Flags(), "{\"FFlagA\": true}");
}

TEST_F(FFlagsEditorTest, NotUtf8AndBrokenPresetsAreRefusedAndLeftAlone) {
    WriteFile(files().fflags, std::string("{\"A\": \"\xC0\xAF\"}"));
    EXPECT_FALSE(FFlagsEditor::Open(files()).has_value());
    WriteFile(files().fflags, "{}");
    WriteFile(files().presets, "[]");
    const Result<FFlagsEditor> broken = FFlagsEditor::Open(files());
    ASSERT_FALSE(broken.has_value());
    EXPECT_NE(broken.error().message.find("The presets file is not one Nightcap wrote. Fix or remove"),
              std::string::npos);
    EXPECT_EQ(ReadFile(files().presets), "[]");
}

TEST_F(FFlagsEditorTest, EditAsTextIsStagedAndNeverCommittedByItself) {
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.Save());
    const std::string presets = ReadFile(files().presets);
    ASSERT_TRUE(editor.ApplyText("{\n  // note\n  \"FFlagA\": true\n}\n").has_value());
    EXPECT_TRUE(editor.IsDirty());
    EXPECT_EQ(ReadFile(files().presets), presets);
    EXPECT_EQ(Flags(), "{\n}\n");
    const auto fault = editor.ApplyText("{\n  \"A\": tru\n}");
    ASSERT_FALSE(fault.has_value());
    EXPECT_EQ(fault.error().line, 2U);
    ASSERT_TRUE(editor.Save());
    EXPECT_EQ(Flags(), "{\n  // note\n  \"FFlagA\": true\n}\n");
}

TEST_F(FFlagsEditorTest, PresetOperationsFollowTheNameRules) {
    FFlagsEditor editor = Open();
    EXPECT_EQ(editor.Create("  ").error(), PresetError::kEmptyName);
    ASSERT_TRUE(editor.Create("  Fast\t"));
    EXPECT_EQ(editor.Create("FAST").error(), PresetError::kNameTaken);
    ASSERT_TRUE(editor.Rename("fast", "Quick"));
    ASSERT_TRUE(editor.Rename("Quick", "QUICK"));
    ASSERT_TRUE(editor.Duplicate("QUICK", UniquePresetName(editor.staged(), "QUICK copy")));
    EXPECT_EQ(editor.Delete("My setup").error(), PresetError::kActivePreset);
    ASSERT_TRUE(editor.Switch("quick"));
    EXPECT_EQ(editor.staged().active, "QUICK");
    ASSERT_TRUE(editor.Rename("QUICK", "Q"));
    EXPECT_EQ(editor.staged().active, "Q");
    ASSERT_TRUE(editor.Delete("My setup"));
    EXPECT_EQ(editor.Delete("nope").error(), PresetError::kNoSuchPreset);
    EXPECT_EQ(editor.SetFlag("Q", "F", std::string("\xFF")).error(), PresetError::kBadValue);
}

TEST_F(FFlagsEditorTest, RowsAreAddressedByNameForLevelsNumbersAndRemoval) {
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.AddCatalogFlag("My setup", "DFFlagTextureQualityOverrideEnabled"));
    EXPECT_EQ(editor.Rows("My setup").at(0).level, 2U);
    ASSERT_TRUE(editor.SetLevel("My setup", "DFIntTextureQualityOverride", 0));
    EXPECT_EQ(editor.Rows("My setup").at(0).level, 0U);
    EXPECT_EQ(editor.SetLevel("My setup", "DFIntTextureQualityOverride", 9).error(), PresetError::kBadValue);
    ASSERT_TRUE(editor.AddCatalogFlag("My setup", "DFIntCSGLevelOfDetailSwitchingDistance"));
    ASSERT_TRUE(editor.SetNumber("My setup", "DFIntCSGLevelOfDetailSwitchingDistance", 120));
    EXPECT_EQ(editor.Rows("My setup").at(1).value, FlagValue(std::int64_t{120}));
    ASSERT_TRUE(editor.AddCatalogFlag("My setup", "DFIntCSGLevelOfDetailSwitchingDistance"));
    EXPECT_EQ(editor.staged().presets[0].flags.size(), 3U);
    ASSERT_TRUE(editor.RemoveRow("My setup", "DFIntTextureQualityOverride"));
    EXPECT_EQ(editor.Rows("My setup").size(), 1U);
    EXPECT_EQ(editor.RemoveRow("My setup", "Nope").error(), PresetError::kNoSuchFlag);
}

TEST_F(FFlagsEditorTest, ASaveAfterAnotherWindowSavedIsRefused) {
    FFlagsEditor first = Open();
    FFlagsEditor second = Open();
    ASSERT_TRUE(first.SetFlag("My setup", "A", true));
    ASSERT_TRUE(first.Save());
    ASSERT_TRUE(second.SetFlag("My setup", "B", true));
    EXPECT_FALSE(second.Save().has_value());
    EXPECT_EQ(Flags(), "{\n  \"A\": true\n}\n");
}

TEST_F(FFlagsEditorTest, ANumberGoesToEveryFlagInItsRowAndStaysIn32Bits) {
    WriteFile(files().fflags, R"({"FIntFRMMaxGrassDistance": 12})");
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.SetNumber("My setup", "FIntFRMMaxGrassDistance", std::int64_t{1} << 40));
    ASSERT_TRUE(editor.Save());
    const auto flags = config::ValidateFflags(Flags());
    ASSERT_TRUE(flags);
    EXPECT_EQ(*flags, (config::FflagValues{
                          {"FIntFRMMaxGrassDistance", "2147483647"}, {"FIntFRMMinGrassDistance", "2147483647"}}));
}

TEST_F(FFlagsEditorTest, IntegerFlagsPast32BitsAreRefused) {
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.SetFlag("My setup", "FIntA", std::int64_t{2147483647}));
    ASSERT_TRUE(editor.SetFlag("My setup", "DFIntB", std::int64_t{-2147483648}));
    ASSERT_TRUE(editor.SetFlag("My setup", "FStringC", std::string("99999999999")));
    EXPECT_EQ(editor.SetFlag("My setup", "FIntA", std::int64_t{2147483648}).error(), PresetError::kOutOfRange);
    EXPECT_EQ(editor.SetFlag("My setup", "SFIntD", std::string("99999999999999999999")).error(),
              PresetError::kOutOfRange);
    const auto fault = editor.ApplyText(R"({"DFIntB": -2147483649})");
    ASSERT_FALSE(fault.has_value());
    EXPECT_EQ(fault.error().kind, config::FflagsFault::Kind::kOutOfRange);
    EXPECT_EQ(fault.error().name, "DFIntB");
}

TEST_F(FFlagsEditorTest, EnablingAPartialCatalogueGroupSavesItsMissingFlags) {
    WriteFile(files().fflags, R"({"FIntFRMMaxGrassDistance": 12})");
    FFlagsEditor editor = Open();
    ASSERT_TRUE(editor.SetOn("My setup", "FIntFRMMaxGrassDistance", false));
    ASSERT_TRUE(editor.Save());
    const auto off = config::ValidateFflags(Flags());
    ASSERT_TRUE(off);
    EXPECT_TRUE(off->empty());

    editor = Open();
    ASSERT_TRUE(editor.SetOn("My setup", "FIntFRMMaxGrassDistance", true));
    ASSERT_TRUE(editor.Save());
    const auto on = config::ValidateFflags(Flags());
    ASSERT_TRUE(on);
    EXPECT_EQ(*on, (config::FflagValues{{"FIntFRMMaxGrassDistance", "12"}, {"FIntFRMMinGrassDistance", "0"}}));
}

}
}
