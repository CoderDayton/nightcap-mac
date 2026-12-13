// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/stat.h>

#include "settings/editor_fixture.h"

namespace nightcap::settings::testing {
namespace {

TEST_F(EditorTest, OpenCreatesTheFirstRunFileAndSaysSo) {
    ConfigEditor& doc = Open();
    EXPECT_EQ(doc.open_report().first_run, FirstRun::kCreated);
    EXPECT_TRUE(std::filesystem::exists(file()));
    EXPECT_EQ(doc.Get("overlay.position"), Value(std::string("bottom_left")));
    EXPECT_FALSE(doc.IsSet("graphics.vsync"));
    for (const Setting& setting : Catalogue()) EXPECT_FALSE(doc.IsChanged(setting.key)) << setting.key;
}

TEST_F(EditorTest, OpenReportsAnImportedAndASkippedOldFile) {
    const std::filesystem::path old = scratch_.path() / "mocktail" / "config.yaml";
    test_support::WriteFile(old, "version: 1\noverlay:\n  fps: true\n");
    Result<ConfigEditor> imported = ConfigEditor::Open({file(), old, {}, 100});
    ASSERT_TRUE(imported.has_value());
    EXPECT_EQ(imported->open_report().first_run, FirstRun::kImported);
    EXPECT_EQ(imported->Get("overlay.fps"), Value(true));
    std::filesystem::remove(file());
    test_support::WriteFile(old, "version: 7\n");
    Result<ConfigEditor> skipped = ConfigEditor::Open({file(), old, {}, 100});
    ASSERT_TRUE(skipped.has_value());
    EXPECT_EQ(skipped->open_report().first_run, FirstRun::kSkipped);
    EXPECT_NE(skipped->open_report().reason.find("starting from the default settings"), std::string::npos);
    EXPECT_EQ(Open().open_report().first_run, FirstRun::kExisting);
}

TEST_F(EditorTest, AFileThatIsNotYamlIsNotOpenedAndLeftAlone) {
    HandEdit("graphics: [\n");
    EXPECT_FALSE(ConfigEditor::Open({file(), {}, {}, 100}).has_value());
    EXPECT_EQ(Disk(), "graphics: [\n");
}

TEST_F(EditorTest, ASavedValueReachesTheLoadedConfigAndReportsWhatChanged) {
    Open("version: 1\n");
    const Result<ChangeSet> set = editor().Set("graphics.vsync", Value(std::string("on")));
    ASSERT_TRUE(set.has_value());
    EXPECT_EQ(set->values, std::vector<std::string>{"graphics.vsync"});
    EXPECT_TRUE(set->needs_restart);
    Put("window.high_dpi", true);
    Put("input.system_cursor", true);
    Put("audio.input_device", std::string("Mic: \"USB\" #2"));
    Put("integrations.discord_rpc.join.button_label", std::string("Come"));
    const config::Settings loaded = Loaded();
    EXPECT_EQ(loaded.graphics.vsync, config::Vsync::kOn);
    EXPECT_TRUE(loaded.window.high_dpi);
    EXPECT_TRUE(loaded.input.system_cursor);
    EXPECT_EQ(loaded.audio.input_device, "Mic: \"USB\" #2");
    EXPECT_EQ(loaded.discord_rpc.join_button_label, "Come");
    EXPECT_EQ(editor().saved_changes(), 5U);
}

TEST_F(EditorTest, ALookKeyFollowsTheThemeUntilItIsTweaked) {
    Open("version: 1\n");
    const ChangeSet themed = editor().SetThemeDefaults({{"launcher.corner_radius", std::int64_t{12}}});
    EXPECT_TRUE(Contains(themed.values, "launcher.corner_radius"));
    EXPECT_EQ(editor().Get("launcher.corner_radius"), Value(std::int64_t{12}));
    EXPECT_FALSE(editor().IsChanged("launcher.corner_radius"));
    EXPECT_FALSE(editor().IsSet("launcher.corner_radius"));

    // A tweak is kept in the file and counts as a change from the theme.
    Put("launcher.corner_radius", std::int64_t{15});
    EXPECT_TRUE(editor().IsChanged("launcher.corner_radius"));
    EXPECT_EQ(Loaded().launcher.corner_radius, 15);

    const ChangeSet other = editor().SetThemeDefaults({{"launcher.corner_radius", std::int64_t{3}}});
    EXPECT_FALSE(Contains(other.values, "launcher.corner_radius"));
    EXPECT_EQ(editor().Get("launcher.corner_radius"), Value(std::int64_t{15}));

    // Back to the theme's own value, or a reset, takes the tweak out of the file.
    Put("launcher.corner_radius", std::int64_t{3});
    EXPECT_FALSE(editor().IsSet("launcher.corner_radius"));
    EXPECT_FALSE(editor().IsChanged("launcher.corner_radius"));
    Put("launcher.corner_radius", std::int64_t{9});
    ASSERT_TRUE(editor().Reset("launcher.corner_radius").has_value());
    EXPECT_FALSE(editor().IsSet("launcher.corner_radius"));
    EXPECT_EQ(editor().Get("launcher.corner_radius"), Value(std::int64_t{3}));

    // Without a theme value, the schema's default is the baseline again.
    const ChangeSet cleared = editor().SetThemeDefaults({});
    EXPECT_TRUE(Contains(cleared.values, "launcher.corner_radius"));
    EXPECT_EQ(editor().Get("launcher.corner_radius"), Value(std::int64_t{7}));
}

TEST_F(EditorTest, ALiveSettingNeedsNoRestart) {
    Open("version: 1\n");
    const Result<ChangeSet> set = editor().Set("overlay.fps", true);
    ASSERT_TRUE(set.has_value());
    EXPECT_FALSE(set->needs_restart);
    EXPECT_TRUE(Contains(set->enabled, "overlay.position"));
}

TEST_F(EditorTest, EveryOfferedChoiceSavesAndLoads) {
    Open();
    for (const Setting& setting : Catalogue()) {
        if (setting.control != Control::kChoice || !editor().IsActive(setting.key)) continue;
        for (const Choice& choice : setting.choices) {
            const Result<ChangeSet> set = editor().Set(setting.key, Value(std::string(choice.value)));
            EXPECT_TRUE(set.has_value()) << setting.key << "=" << choice.value << ": " << set.error().message;
            Loaded();
        }
    }
}

TEST_F(EditorTest, AnUnsetValueIsCommentedOutAndCanComeBack) {
    Open("version: 1\ngraphics:\n  vsync: on\n");
    Put("graphics.vsync", Value());
    EXPECT_EQ(Disk(), "version: 1\n# graphics:\n  # vsync: on\n");
    Put("graphics.vsync", std::string("on"));
    EXPECT_EQ(Disk(), "version: 1\ngraphics:\n  vsync: on\n");
}

TEST_F(EditorTest, AValueTheLoaderRefusesIsNotSaved) {
    Open("version: 1\n");
    const Result<ChangeSet> set = editor().Set("graphics.vsync", std::string("sideways"));
    ASSERT_FALSE(set.has_value());
    EXPECT_EQ(set.error().message, "graphics.vsync must be on or off");
    EXPECT_EQ(Disk(), "version: 1\n");
    EXPECT_FALSE(editor().Set("integrations.discord_rpc.text.playing", std::string()).has_value());
    EXPECT_FALSE(editor().CanUndo());
    EXPECT_EQ(editor().saved_changes(), 0U);
}

TEST_F(EditorTest, ATextCanBeEmptiedOrPutBackToItsDefault) {
    Open("version: 1\n");
    Put("integrations.discord_rpc.text.state", std::string());
    EXPECT_EQ(editor().Get("integrations.discord_rpc.text.state"), Value(std::string()));
    EXPECT_TRUE(editor().IsChanged("integrations.discord_rpc.text.state"));
    Put("integrations.discord_rpc.text.state", Value());
    EXPECT_EQ(editor().Get("integrations.discord_rpc.text.state"), Value(std::string("by {creator_name}")));
    EXPECT_FALSE(editor().IsSet("integrations.discord_rpc.text.state"));
}

TEST_F(EditorTest, SavingTheValueHeldChangesNothing) {
    Open("version: 1\noverlay:\n  fps: true\n");
    const Result<ChangeSet> set = editor().Set("overlay.fps", true);
    ASSERT_TRUE(set.has_value());
    EXPECT_TRUE(set->empty());
    EXPECT_EQ(editor().saved_changes(), 0U);
    EXPECT_FALSE(editor().CanUndo());
}

TEST_F(EditorTest, EverySaveKeepsTheFilePrivate) {
    Open("version: 1\n");
    ::chmod(file().c_str(), 0644);
    Put("overlay.fps", true);
    struct stat info{};
    ASSERT_EQ(::stat(file().c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600U);
}

TEST_F(EditorTest, AHandEditToTheSameKeyIsKeptAndTheEditIsRefused) {
    Open("version: 1\n");
    HandEdit("version: 1\ngraphics:\n  vsync: off\n");
    const Result<ChangeSet> set = editor().Set("graphics.vsync", std::string("on"));
    ASSERT_FALSE(set.has_value());
    EXPECT_NE(set.error().message.find("graphics.vsync changed on disk"), std::string::npos);
    ASSERT_TRUE(editor().Refresh().has_value());
    EXPECT_EQ(editor().Get("graphics.vsync"), Value(std::string("off")));
    Put("graphics.vsync", std::string("on"));
}

TEST_F(EditorTest, AnUnrelatedHandEditIsKeptAndTheChangeStillSaves) {
    Open("version: 1\n");
    HandEdit("version: 1\nwindow:\n  title: Mine\n");
    Put("overlay.fps", true);
    EXPECT_EQ(Loaded().window.title, "Mine");
    EXPECT_TRUE(Loaded().overlay.fps);
}

TEST_F(EditorTest, AutomaticUpdatesIsOnUntilTurnedOffAndIsValidatedByTheUpdater) {
    Open("version: 1\n", {[](std::string_view text) -> std::optional<std::string> {
             if (text.find("automatic: maybe") != std::string_view::npos)
                 return "updates.automatic must be true or false";
             return std::nullopt;
         }});
    EXPECT_EQ(editor().Get("updates.automatic"), Value(true));
    Put("updates.automatic", false);
    EXPECT_NE(Disk().find("updates:\n  automatic: false\n"), std::string::npos);
    const Result<ChangeSet> refused = editor().Set("updates.automatic", std::string("maybe"));
    ASSERT_FALSE(refused.has_value());
    EXPECT_EQ(refused.error().message, "updates.automatic must be true or false");
}

TEST_F(EditorTest, TakingOutTheLastKeyLeavesAFileThatLoads) {
    Open("version: 1\noverlay:\n  fps: true\n");
    Put("overlay.fps", Value());
    Loaded();
    EXPECT_TRUE(editor().Reset("overlay.fps").has_value());
    Put("overlay.fps", false);
    EXPECT_TRUE(editor().IsChanged("overlay.fps") == false);
}

}
}
