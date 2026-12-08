// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <random>

#include "settings/editor_fixture.h"

namespace nightcap::settings::testing {
namespace {

TEST_F(EditorTest, UndoPutsTheFileBackByteForByteAndRedoAgain) {
    const std::string original = "version: 1\n# my comment\ngraphics:\n  vsync: off\n";
    Open(original);
    Put("graphics.vsync", std::string("on"));
    Put("overlay.fps", true);
    const std::string after = Disk();
    ASSERT_TRUE(editor().Undo().has_value());
    const Result<ChangeSet> undone = editor().Undo();
    ASSERT_TRUE(undone.has_value());
    EXPECT_EQ(undone->values, std::vector<std::string>{"graphics.vsync"});
    EXPECT_EQ(Disk(), original);
    EXPECT_FALSE(editor().CanUndo());
    ASSERT_TRUE(editor().Redo().has_value());
    ASSERT_TRUE(editor().Redo().has_value());
    EXPECT_EQ(Disk(), after);
    EXPECT_FALSE(editor().CanRedo());
}

TEST_F(EditorTest, ANewEditClearsRedoAndHistoryKeepsAHundredSteps) {
    Open("version: 1\n");
    for (int i = 1; i <= 105; ++i) Put("window.width", std::int64_t{i});
    int undone = 0;
    while (editor().CanUndo()) {
        ASSERT_TRUE(editor().Undo().has_value());
        ++undone;
    }
    EXPECT_EQ(undone, 100);
    EXPECT_EQ(editor().Get("window.width"), Value(std::int64_t{5}));
    Put("window.height", std::int64_t{9});
    EXPECT_FALSE(editor().CanRedo());
}

TEST_F(EditorTest, UndoKeepsAnUnrelatedHandEditMadeInBetween) {
    Open("version: 1\n");
    Put("overlay.fps", true);
    HandEdit(Disk() + "window:\n  title: Mine\n");
    ASSERT_TRUE(editor().Undo().has_value());
    EXPECT_FALSE(Loaded().overlay.fps);
    EXPECT_EQ(Loaded().window.title, "Mine");
}

TEST_F(EditorTest, UndoAfterAHandEditOfTheSameKeyIsRefusedAndTakesTheDiskIn) {
    Open("version: 1\n");
    Put("graphics.vsync", std::string("on"));
    HandEdit("version: 1\ngraphics:\n  vsync: off\n");
    EXPECT_FALSE(editor().Undo().has_value());
    EXPECT_EQ(editor().Get("graphics.vsync"), Value(std::string("off")));
    EXPECT_FALSE(editor().CanUndo());
    EXPECT_EQ(Disk(), "version: 1\ngraphics:\n  vsync: off\n");
}

TEST_F(EditorTest, RefreshReportsHandEditsAndDropsTheirHistory) {
    Open("version: 1\n");
    Put("overlay.fps", true);
    Put("window.width", std::int64_t{800});
    HandEdit("version: 1\noverlay:\n  fps: false\nwindow:\n  width: 800\n  title: Mine\n");
    const Result<ChangeSet> refreshed = editor().Refresh();
    ASSERT_TRUE(refreshed.has_value());
    EXPECT_TRUE(Contains(refreshed->values, "overlay.fps"));
    EXPECT_TRUE(Contains(refreshed->values, "window.title"));
    EXPECT_FALSE(Contains(refreshed->values, "window.width"));
    ASSERT_TRUE(editor().CanUndo());
    ASSERT_TRUE(editor().Undo().has_value());
    EXPECT_EQ(Loaded().window.width, 1280);
    EXPECT_EQ(Loaded().window.title, "Mine");
    EXPECT_FALSE(editor().CanUndo());
    EXPECT_TRUE(editor().Refresh()->empty());
}

struct Step {
    std::string_view key;
    Value value;
};

std::vector<Step> Pool() {
    return {
        {"graphics.vsync", std::string("on")},
        {"graphics.vsync", Value()},
        {"overlay.fps", true},
        {"overlay.fps", false},
        {"overlay.position", std::string("top_right")},
        {"window.width", std::int64_t{1024}},
        {"window.width", Value()},
        {"network.proxy", std::string("127.0.0.1:8080")},
        {"network.proxy", Value()},
        {"integrations.discord_rpc.text.state", std::string()},
        {"integrations.discord_rpc.text.state", Value()},
        {"updates.automatic", false}};
}

TEST_F(EditorTest, PropertyEditUndoRedoRoundTripsTheText) {
    const std::vector<Step> pool = Pool();
    for (unsigned seed = 1; seed <= 6; ++seed) {
        std::mt19937 random(seed);
        const std::string original = "version: 1\n# kept\n";
        std::filesystem::remove(file());
        Open(original);
        bool hand_edited = false;
        for (int i = 0; i < 20; ++i) {
            const Step& step = pool[random() % pool.size()];
            Put(step.key, step.value);
            if (random() % 4 == 0) {
                HandEdit(Disk() + "# hand " + std::to_string(i) + "\n");
                hand_edited = true;
                if (random() % 2 == 0) {
                    ASSERT_TRUE(editor().Refresh().has_value());
                }
            }
            if (!editor().CanUndo() || random() % 2 == 0) continue;
            const std::string before = Disk();
            ASSERT_TRUE(editor().Undo().has_value()) << seed << ":" << i;
            ASSERT_TRUE(editor().Redo().has_value()) << seed << ":" << i;
            EXPECT_EQ(Disk(), before) << seed << ":" << i;
        }
        if (hand_edited) continue;
        const std::string final_text = Disk();
        while (editor().CanUndo()) {
            ASSERT_TRUE(editor().Undo().has_value());
        }
        EXPECT_EQ(Disk(), original) << seed;
        while (editor().CanRedo()) {
            ASSERT_TRUE(editor().Redo().has_value());
        }
        EXPECT_EQ(Disk(), final_text) << seed;
    }
}

}
}
