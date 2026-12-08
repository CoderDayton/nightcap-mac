// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/pan_jump_log.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace nightcap::window {
namespace {

platform::MouseMotionEvent Motion(float x, float y, float dx, float dy, bool relative, std::uint32_t buttons = 4) {
    return platform::MouseMotionEvent{x, y, dx, dy, buttons, relative};
}

std::vector<std::string> Lines(const PanNotes& notes) {
    std::vector<std::string> lines;
    for (const PanNote& note : notes) lines.push_back(Describe(note));
    return lines;
}

TEST(PanJumpLogTest, SaysNothingBeforeTheFirstPan) {
    PanJumpLog log;
    EXPECT_TRUE(log.Feed(Motion(10, 10, 300, 0, false)).empty());
}

TEST(PanJumpLogTest, SummarisesAPanAndReportsJumps) {
    PanJumpLog log;
    log.Feed(Motion(100, 50, 0, 0, false));
    EXPECT_TRUE(log.Feed(Motion(0, 0, 3, -2, true)).empty());
    EXPECT_EQ(Lines(log.Feed(Motion(0, 0, 120.4F, 1, true))),
              (std::vector<std::string>{"  [cursor] drag 1 jump: delta=120,1 at #2 relative=1 buttons=4\n"}));
    log.Feed(Motion(0, 0, 1, 1, true));
    EXPECT_EQ(Lines(log.Feed(Motion(130, 40, -150, 0, false, 0))),
              (std::vector<std::string>{
                  "  [cursor] drag 1: events=3 first=3,-2 largest=120,1@2 total=124,0 release=+30,-10 next=-150,0\n",
                  "  [cursor] drag 1 jump: delta=-150,0 at release+1 relative=0 buttons=0\n"}));
    EXPECT_TRUE(log.Feed(Motion(131, 40, 1, 0, false)).empty());
    EXPECT_EQ(Lines(log.Feed(Motion(0, 40, 0, 101, false))),
              (std::vector<std::string>{"  [cursor] drag 1 jump: delta=0,101 at release+3 relative=0 buttons=4\n"}));
    EXPECT_TRUE(log.Feed(Motion(0, 40, 0, 500, false)).empty()) << "only three events are watched";
}

TEST(PanJumpLogTest, NotesCarryTheMeasurementsNotJustText) {
    PanJumpLog log;
    log.Feed(Motion(10, 10, 0, 0, false));
    log.Feed(Motion(0, 0, 4, 3, true));
    const PanNotes notes = log.Feed(Motion(12, 9, 0, 0, false));
    ASSERT_EQ(notes.size(), 1U);
    const PanSummary* summary = std::get_if<PanSummary>(notes.begin());
    ASSERT_NE(summary, nullptr);
    EXPECT_EQ(summary->motions, 1U);
    EXPECT_EQ(summary->largest, (PanVector{4, 3}));
    EXPECT_EQ(summary->landing, (PanVector{2, -1}));
}

TEST(PanJumpLogTest, APanWithoutAnEarlierPositionHasNoLanding) {
    PanJumpLog log;
    log.Feed(Motion(0, 0, 1, 2, true));
    EXPECT_EQ(Lines(log.Feed(Motion(5, 5, 0, 0, false))),
              (std::vector<std::string>{"  [cursor] drag 1: events=1 first=1,2 largest=1,2@1 total=1,2 next=0,0\n"}));
}

TEST(PanJumpLogTest, StopsAfterThreeHundredPans) {
    PanJumpLog log;
    for (std::size_t i = 0; i < PanJumpLog::kPanLimit; ++i) {
        log.Feed(Motion(0, 0, 1, 1, true));
        log.Feed(Motion(0, 0, 0, 0, false));
    }
    EXPECT_EQ(Lines(log.Feed(Motion(0, 0, 500, 1, true))),
              (std::vector<std::string>{"  [cursor] drag logging stopped after 300 drags\n"}));
    EXPECT_TRUE(log.Feed(Motion(0, 0, 0, 0, false)).empty());
    EXPECT_TRUE(log.Feed(Motion(0, 0, 900, 0, true)).empty());
}

}
}
