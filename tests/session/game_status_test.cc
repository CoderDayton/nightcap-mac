// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/game_status.h"

#include <optional>
#include <string>

#include <gtest/gtest.h>

namespace nightcap::session {
namespace {

std::string Line(const std::string& json) {
    return "2026-11-17T01:13:02.661Z,0.66,e8560000,6 [FLog::Output] [BloxstrapRPC] " + json;
}

GameStatus Parsed(const std::string& json) {
    const std::optional<GameStatus> status = ParseGameStatus(Line(json));
    EXPECT_TRUE(status.has_value()) << json;
    return status.value_or(GameStatus{});
}

TEST(GameStatusParse, IgnoresOtherLinesAndCommands) {
    EXPECT_FALSE(ParseGameStatus("[FLog::Output] hello"));
    EXPECT_FALSE(ParseGameStatus(Line(R"({"command":"SetLaunchData","data":"x"})")));
    EXPECT_FALSE(ParseGameStatus(Line("{not json")));
    EXPECT_FALSE(ParseGameStatus(Line(R"({"command":"SetRichPresence","data":"text"})")));
}

TEST(GameStatusParse, ReadsTextAndTimes) {
    const GameStatus status = Parsed(
        R"({"command":"SetRichPresence","data":{"details":"Wave 12","state":"Squad of 4","timeStart":1700000000,"timeEnd":0}})");
    EXPECT_EQ(status.details.change, Change::kSet);
    EXPECT_EQ(status.details.value, "Wave 12");
    EXPECT_EQ(status.state.value, "Squad of 4");
    EXPECT_EQ(status.start.change, Change::kSet);
    EXPECT_EQ(status.start.value, 1700000000);
    EXPECT_EQ(status.end.change, Change::kClear);
    EXPECT_EQ(status.large.asset.change, Change::kKeep);
}

TEST(GameStatusParse, ResetEmptyAndBadText) {
    const GameStatus status =
        Parsed(R"({"command":"SetRichPresence","data":{"details":"<reset>","state":"","timeStart":-5}})");
    EXPECT_EQ(status.details.change, Change::kRestore);
    EXPECT_EQ(status.state.change, Change::kClear);
    EXPECT_EQ(status.start.change, Change::kKeep);
    EXPECT_EQ(Parsed(R"({"command":"SetRichPresence","data":{"details":"a\nb"}})").details.change, Change::kKeep);
    EXPECT_EQ(Parsed(R"({"command":"SetRichPresence","data":{"details":7}})").details.change, Change::kKeep);
}

TEST(GameStatusParse, LongTextIsCutOnACharacter) {
    const GameStatus status =
        Parsed(R"({"command":"SetRichPresence","data":{"details":")" + std::string(127, 'a') + "\xC3\xA9" + R"("}})");
    EXPECT_EQ(status.details.value, std::string(127, 'a'));
}

TEST(GameStatusParse, ReadsImages) {
    const GameStatus status =
        Parsed(R"({"command":"SetRichPresence","data":{"largeImage":{"assetId":"rbxassetid://123","hoverText":"Map"},)"
               R"("smallImage":{"assetId":456}}})");
    EXPECT_EQ(status.large.asset.change, Change::kSet);
    EXPECT_EQ(status.large.asset.value, 123);
    EXPECT_EQ(status.large.text.value, "Map");
    EXPECT_EQ(status.small.asset.value, 456);
    EXPECT_EQ(status.small.text.change, Change::kKeep);

    const GameStatus cleared =
        Parsed(R"({"command":"SetRichPresence","data":{"largeImage":{"clear":true},"smallImage":{"reset":true}}})");
    EXPECT_EQ(cleared.large.asset.change, Change::kClear);
    EXPECT_EQ(cleared.large.text.change, Change::kClear);
    EXPECT_EQ(cleared.small.asset.change, Change::kRestore);
    EXPECT_EQ(cleared.small.text.change, Change::kRestore);

    const GameStatus bad = Parsed(R"({"command":"SetRichPresence","data":{"largeImage":{"assetId":"abc"}}})");
    EXPECT_EQ(bad.large.asset.change, Change::kKeep);
    EXPECT_EQ(Parsed(R"({"command":"SetRichPresence","data":{"largeImage":{"assetId":0}}})").large.asset.change,
              Change::kKeep);
}

TEST(GameStatusMerge, LaterChangesReplaceAndKeepLeavesFields) {
    GameStatus held;
    EXPECT_TRUE(Merge(held, Parsed(R"({"command":"SetRichPresence","data":{"details":"A","state":"B"}})")));
    EXPECT_TRUE(Merge(held, Parsed(R"({"command":"SetRichPresence","data":{"details":"<reset>"}})")));
    EXPECT_EQ(held.details.change, Change::kKeep);
    EXPECT_EQ(held.state.value, "B");
    EXPECT_FALSE(Merge(held, Parsed(R"({"command":"SetRichPresence","data":{"state":"B"}})")));
}

}
}
