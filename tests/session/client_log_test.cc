// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/client_log.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace nightcap::session {
namespace {

namespace fs = std::filesystem;

TEST(ParseGameEvent, ReadsTheJoinLine) {
    const auto event = ParseGameEvent(
        "2026-11-12T13:54:02.235Z,0.2,81a00040,6 [FLog::Output] ! Joining game "
        "'0f3c1d2e-aaaa-bbbb-cccc-123456789abc' place 920587237 at 128.116.1.2");
    ASSERT_TRUE(event);
    EXPECT_EQ(event->kind, GameEvent::Kind::kJoining);
    EXPECT_EQ(event->job_id, "0f3c1d2e-aaaa-bbbb-cccc-123456789abc");
    EXPECT_EQ(event->place_id, 920587237);
    EXPECT_EQ(event->address, "128.116.1.2");
}

TEST(ParseGameEvent, ReadsTheServerLine) {
    const auto event = ParseGameEvent(
        "[FLog::Network] UDMUX Address = 128.116.45.9, Port = 56123 | RCC Server Address = 10.0.0.1, Port = 1");
    ASSERT_TRUE(event);
    EXPECT_EQ(event->kind, GameEvent::Kind::kServer);
    EXPECT_EQ(event->address, "128.116.45.9");
    EXPECT_EQ(event->port, 56123);
}

constexpr std::string_view kTransportLine =
    "2026-12-17T22:51:17.828Z,14.828309,d05f76c0,6,Info [DFLog::NetworkClient] Transport selection: "
    "useRbxTransportEnabled=true, selectedTransport=RbxTransport, rccPort=52902, DatacenterId=26620";
constexpr std::string_view kServerLine =
    "[FLog::Network] UDMUX Address = 128.116.33.33, Port = 52902 | RCC Server Address = 10.17.6.201, Port = 52902";

TEST(ParseDatacenterId, ReadsRobloxsTransportLine) {
    EXPECT_EQ(ParseDatacenterId(kTransportLine), 26620U);
    EXPECT_FALSE(ParseDatacenterId("Transport selection: rccPort=52902"));
    EXPECT_FALSE(ParseDatacenterId("DatacenterId="));
    EXPECT_FALSE(ParseDatacenterId("DatacenterId=0"));
    EXPECT_FALSE(ParseDatacenterId("DatacenterId=99999999999"));
}

TEST(GameEventReader, GivesTheDatacenterToTheNextServerOnly) {
    GameEventReader reader;
    EXPECT_FALSE(reader.Read(kTransportLine));
    const std::optional<GameEvent> first = reader.Read(kServerLine);
    ASSERT_TRUE(first);
    EXPECT_EQ(DescribeServerJoin(*first), "  [server-info] joined server=128.116.33.x:52902 datacenter=26620");
    const std::optional<GameEvent> rejoin = reader.Read(kServerLine);
    ASSERT_TRUE(rejoin);
    EXPECT_EQ(DescribeServerJoin(*rejoin), "  [server-info] joined server=128.116.33.x:52902 datacenter=unknown");
}

TEST(ParseGameEvent, ReadsPlayingAndLeaving) {
    EXPECT_EQ(ParseGameEvent("[FLog::GameJoinLoadTime] Report game_join_loadtime: placeid:1")->kind,
              GameEvent::Kind::kPlaying);
    EXPECT_EQ(ParseGameEvent("[FLog::SingleSurfaceApp] leaveUGCGameInternal")->kind, GameEvent::Kind::kLeft);
    EXPECT_EQ(ParseGameEvent("[FLog::Network] Time to disconnect replication data: 0.01")->kind,
              GameEvent::Kind::kLeft);
}

// A teleport joins the next server, then logs the old one's disconnect: that is not leaving the game.
TEST(GameEventReader, ATeleportsOldServerDisconnectIsNotLeaving) {
    GameEventReader reader;
    const auto kind = [&](std::string_view line) {
        const std::optional<GameEvent> event = reader.Read(line);
        return event ? std::optional<GameEvent::Kind>(event->kind) : std::nullopt;
    };
    EXPECT_EQ(kind("[FLog::SessionTransitionFSM] Teleported."), std::nullopt);
    EXPECT_EQ(kind("[FLog::Output] ! Joining game 'b' place 1 at 10.0.0.2"), GameEvent::Kind::kJoining);
    EXPECT_EQ(kind("[FLog::GameJoinLoadTime] Report game_join_loadtime: sid:x"), GameEvent::Kind::kPlaying);
    EXPECT_EQ(kind("[FLog::Network] Time to disconnect replication data: 0.139299"), std::nullopt);
    // Leaving the second server, and any later disconnect, still count.
    EXPECT_EQ(kind("[FLog::Network] Time to disconnect replication data: 0.2"), GameEvent::Kind::kLeft);
    EXPECT_EQ(kind("[FLog::SingleSurfaceApp] leaveUGCGameInternal"), GameEvent::Kind::kLeft);
}

// Some teleports log the old server's disconnect just before "Teleported.": a later disconnect is a real leave.
TEST(GameEventReader, ATeleportAfterItsDisconnectLeavesLaterDisconnectsAlone) {
    GameEventReader reader;
    const auto kind = [&](std::string_view line) {
        const std::optional<GameEvent> event = reader.Read(line);
        return event ? std::optional<GameEvent::Kind>(event->kind) : std::nullopt;
    };
    EXPECT_EQ(kind("[FLog::Network] Time to disconnect replication data: 0.222982"), GameEvent::Kind::kLeft);
    EXPECT_EQ(kind("[FLog::SessionTransitionFSM] Teleported."), std::nullopt);
    EXPECT_EQ(kind("[FLog::Output] ! Joining game 'b' place 1 at 10.0.0.2"), GameEvent::Kind::kJoining);
    EXPECT_EQ(kind("[FLog::GameJoinLoadTime] Report game_join_loadtime: sid:x"), GameEvent::Kind::kPlaying);
    EXPECT_EQ(kind("[FLog::Network] Time to disconnect replication data: 0.3"), GameEvent::Kind::kLeft);
}

// A teleport that never joins a new server keeps the player where they were.
TEST(GameEventReader, ATeleportThatJoinsNothingLeavesDisconnectsAlone) {
    GameEventReader reader;
    EXPECT_FALSE(reader.Read("[FLog::SessionTransitionFSM] Teleported."));
    const std::optional<GameEvent> event = reader.Read("[FLog::Network] Time to disconnect replication data: 0.3");
    ASSERT_TRUE(event);
    EXPECT_EQ(event->kind, GameEvent::Kind::kLeft);
}

// A reserved-server teleport from a 0.2.6 report: its disconnect counts as leaving the server, but the player is
// still in the game, so window.close_on_leave keeps it open. Leaving logs leaveUGCGameInternal before the disconnect.
TEST(GameEventReader, OnlyThePlayerLeavingClosesTheGame) {
    GameEventReader reader;
    std::vector<GameEvent> events;
    const auto read = [&](std::string_view line) {
        if (std::optional<GameEvent> event = reader.Read(line)) events.push_back(*event);
    };
    read(
        "[FLog::GameJoinUtil] GameJoinUtil::initiateTeleportToReservedServer: URL: https://gamejoin.roblox.com/v1/"
        "join-reserved-game BODY: {\"placeId\":17541193}");
    read("2026-12-21T19:32:01.624Z,14.624157,c05f76c0,7 [FLog::Network] Time to disconnect replication data: 0.310209");
    read("2026-12-21T19:32:01.675Z,14.675977,c05f76c0,6 [FLog::SessionTransitionFSM] Teleported.");
    read(
        "2026-12-21T19:32:01.680Z,14.680699,c05f76c0,6 [FLog::Output] ! Joining game "
        "'28a326c1-5f7c-4635-93f5-9ec9915ad435' place 17541193 at 10.34.0.20");
    read("2026-12-21T19:32:01.680Z,14.680716,c05f76c0,6 [FLog::GameJoinLoadTime] Report game_join_loadtime: sid:x");
    ASSERT_EQ(events.size(), 4U);
    EXPECT_EQ(events[1].kind, GameEvent::Kind::kLeft);
    for (const GameEvent& event : events) EXPECT_FALSE(PlayerLeft(event));

    events.clear();
    read("2026-12-21T17:12:06.669Z,1088.669922,a6227440,6 [FLog::SingleSurfaceApp] leaveUGCGameInternal");
    read("2026-12-21T17:12:06.680Z,1088.680908,ff96c0,7 [FLog::Network] Time to disconnect replication data: 0.045610");
    ASSERT_EQ(events.size(), 2U);
    EXPECT_TRUE(PlayerLeft(events[0]));
    EXPECT_FALSE(PlayerLeft(events[1]));
}

TEST(GameEventReader, ADisconnectWithoutATeleportIsLeaving) {
    GameEventReader reader;
    const std::optional<GameEvent> event = reader.Read("[FLog::Network] Time to disconnect replication data: 0.01");
    ASSERT_TRUE(event);
    EXPECT_EQ(event->kind, GameEvent::Kind::kLeft);
}

TEST(ParseGameEvent, TellsPublicJoinsFromPrivateOnes) {
    const auto standard = ParseGameEvent(
        "[FLog::GameJoinUtil] GameJoinUtil::joinGamePostStandard: URL: https://gamejoin.roblox.com/v1/join-game BODY: "
        "{}");
    ASSERT_TRUE(standard);
    EXPECT_EQ(standard->kind, GameEvent::Kind::kJoinRequest);
    EXPECT_TRUE(standard->public_server);
    const auto server = ParseGameEvent(
        "[FLog::GameJoinUtil] GameJoinUtil::joinGamePostPrivateServer: URL: https://gamejoin.roblox.com/v1/"
        "join-private-game BODY: {\"accessCode\":\"x\"}");
    ASSERT_TRUE(server);
    EXPECT_EQ(server->kind, GameEvent::Kind::kJoinRequest);
    EXPECT_FALSE(server->public_server);
    EXPECT_FALSE(ParseGameEvent("[FLog::GameJoinUtil] GameJoinUtil::processing join parameters"));
}

TEST(ParseGameEvent, KeepsTheCodesAPrivateJoinUsed) {
    const auto link = ParseGameEvent(
        "[FLog::GameJoinUtil] GameJoinUtil::joinGamePostPrivateServer: URL: https://gamejoin.roblox.com/v1/"
        "join-private-game BODY: {\"placeId\":42,\"accessCode\":\"9a1f-77\",\"linkCode\":\"0123456789\"}");
    ASSERT_TRUE(link);
    EXPECT_EQ(link->access_code, "9a1f-77");
    EXPECT_EQ(link->link_code, "0123456789");
    const auto reserved = ParseGameEvent(
        "[FLog::GameJoinUtil] GameJoinUtil::initiateTeleportToReservedServer: "
        "request=RequestPrivateGame&placeId=42&accessCode=c0de-1&linkCode=&privateGameMode=ReservedServer");
    ASSERT_TRUE(reserved);
    EXPECT_EQ(reserved->access_code, "c0de-1");
    EXPECT_TRUE(reserved->link_code.empty());
    const auto odd = ParseGameEvent(
        "[FLog::GameJoinUtil] GameJoinUtil::joinGamePostPrivateServer: URL: x BODY: {\"accessCode\":\"a&b\","
        "\"linkCode\":null}");
    ASSERT_TRUE(odd);
    EXPECT_TRUE(odd->access_code.empty()) << "a code that can't go into a link is dropped";
    EXPECT_TRUE(odd->link_code.empty());
}

TEST(ParseGameEvent, ReadsTheJoinTypePlaceTimeAndFailure) {
    const auto follow = ParseGameEvent(
        "2026-11-23T01:48:20.132Z,17.1,96bd4dc0,6,Info [FLog::GameJoinUtil] GameJoinUtil::joinGamePostSpecificUser: "
        "URL: "
        "https://gamejoin.roblox.com/v1/play-with-user BODY: "
        "{\"userIdToFollow\":2450949836,\"placeId\":113882854711551,"
        "\"gameJoinAttemptId\":\"87d7\"}");
    ASSERT_TRUE(follow);
    EXPECT_EQ(follow->kind, GameEvent::Kind::kJoinRequest);
    EXPECT_EQ(follow->join_type, "follow");
    EXPECT_EQ(follow->place_id, 113882854711551);
    EXPECT_TRUE(follow->public_server);

    const std::pair<const char*, const char*> types[] = {
        {"joinGamePostStandard", "public"},
        {"joinGamePostGameInstance", "server"},
        {"joinGamePostPlayTogetherGame", "play-together"},
        {"initiateTeleportToPlace", "teleport"},
        {"initiateTeleportToInstance", "teleport"},
        {"joinGamePostPrivateServer", "private"},
        {"joinGamePostReservedServer", "reserved"},
        {"joinGamePostPrivateParty", "party"},
        {"initiateTeleportToReservedServer", "teleport-reserved"}};
    for (const auto& [method, type] : types) {
        const auto event =
            ParseGameEvent(std::string("[FLog::GameJoinUtil] GameJoinUtil::") + method + ": URL: x BODY: {}");
        ASSERT_TRUE(event) << method;
        EXPECT_EQ(event->join_type, type) << method;
        EXPECT_EQ(event->place_id, 0) << method;
    }

    const auto playing = ParseGameEvent(
        "[FLog::GameJoinLoadTime] Report game_join_loadtime: sid:a1, clienttime:1795398501.3299999237, "
        "join_time:0.39940162999999984095, referral_page:, placeid:113882854711551");
    ASSERT_TRUE(playing);
    EXPECT_EQ(playing->kind, GameEvent::Kind::kPlaying);
    EXPECT_NEAR(playing->join_seconds, 0.3994, 1e-4);

    const auto failed = ParseGameEvent(
        "2026-11-21T15:19:46.004Z,1140.0,595f86c0,6,Info [FLog::GameJoinUtil] Game join failed.  Here's why: Followed "
        "user "
        "has left the experience");
    ASSERT_TRUE(failed);
    EXPECT_EQ(failed->kind, GameEvent::Kind::kJoinFailed);
    EXPECT_EQ(failed->reason, "Followed user has left the experience");
    EXPECT_EQ(ParseGameEvent("[FLog::GameJoinUtil] Game join failed.")->reason, "");
    EXPECT_FALSE(ParseGameEvent("[FLog::GameJoinUtil] Game join succeeded."));
}

TEST(ParseGameEvent, IgnoresOtherLines) {
    EXPECT_FALSE(ParseGameEvent("[FLog::Output] (AppDelegate) applicationDidFinishLaunching"));
    EXPECT_FALSE(ParseGameEvent("[FLog::Output] ! Joining game '' place 5 at 1.2.3.4"));
    EXPECT_FALSE(ParseGameEvent("[FLog::Output] ! Joining game 'x' place nope"));
}

class ClientLogTailTest : public ::testing::Test {
protected:
    void SetUp() override {
        dir_ = fs::path(::testing::TempDir()) / ("client_log_" + std::to_string(getpid()));
        fs::remove_all(dir_);
        fs::create_directories(dir_);
        tail_.PrepareForTesting(dir_, [this](std::string_view line) { lines_.emplace_back(line); });
    }
    void TearDown() override { fs::remove_all(dir_); }

    void Append(const char* name, const std::string& text) { std::ofstream(dir_ / name, std::ios::app) << text; }

    fs::path dir_;
    ClientLogTail tail_;
    std::vector<std::string> lines_;
};

TEST_F(ClientLogTailTest, HandsOnCompleteLinesAsTheyAreWritten) {
    Append("a_last.log", "one\ntw");
    tail_.PollForTesting();
    EXPECT_EQ(lines_, (std::vector<std::string>{"one"}));
    Append("a_last.log", "o\nthree\n");
    tail_.PollForTesting();
    EXPECT_EQ(lines_, (std::vector<std::string>{"one", "two", "three"}));
    tail_.PollForTesting();
    EXPECT_EQ(lines_.size(), 3u);
}

TEST_F(ClientLogTailTest, SkipsALogFromBeforeItStarted) {
    Append("old_last.log", "old\n");
    fs::last_write_time(dir_ / "old_last.log", fs::file_time_type::clock::now() - std::chrono::hours(1));
    Append("notes.txt", "not a log\n");
    tail_.PollForTesting();
    EXPECT_TRUE(lines_.empty());
}

TEST_F(ClientLogTailTest, FollowsANewerLog) {
    Append("a_last.log", "a\n");
    tail_.PollForTesting();
    fs::last_write_time(dir_ / "a_last.log", fs::file_time_type::clock::now() - std::chrono::milliseconds(500));
    Append("b_last.log", "b\n");
    tail_.PollForTesting();
    EXPECT_EQ(lines_, (std::vector<std::string>{"a", "b"}));
}

// Studio writes into the same folder, and a playtest it left earlier would read as the Player leaving its game.
TEST_F(ClientLogTailTest, LeavesStudiosLogAlone) {
    const char* const player = "0.751.0.7511605_20261227T201940Z_Player_2fc58_last.log";
    Append(player, "joined\n");
    tail_.PollForTesting();
    fs::last_write_time(dir_ / player, fs::file_time_type::clock::now() - std::chrono::milliseconds(500));
    Append("0.751.0.7511605_20261227T152348Z_Studio_cc583_last.log", "studio left\n");
    tail_.PollForTesting();
    EXPECT_EQ(lines_, (std::vector<std::string>{"joined"}));
}

TEST(ServerFallbackTest, AFailedJoinToAGoneServerJoinsThePlaceInstead) {
    const std::optional<GameEvent> request = ParseGameEvent(
        "2026-12-01T06:47:53.921Z,0.9,72fcddc0,6,Info [FLog::GameJoinUtil] GameJoinUtil::joinGamePostGameInstance: "
        "URL: "
        "https://gamejoin.roblox.com/v1/join-game-instance BODY: {\"placeId\":142823291,\"gameId\":\"ee1cd820-1e55\"}");
    ASSERT_TRUE(request);
    EXPECT_EQ(PlaceLinkAfterFailedJoin(*request), "roblox://experiences/start?placeId=142823291");
}

TEST(ServerFallbackTest, OtherFailedJoinsAreLeftAlone) {
    for (const char* method : {"joinGamePostStandard", "joinGamePostPrivateServer", "joinGamePostSpecificUser"}) {
        const std::optional<GameEvent> request = ParseGameEvent(
            std::string("2026-12-01T06:47:53.921Z,0.9,72fcddc0,6,Info [FLog::GameJoinUtil] GameJoinUtil::") + method +
            ": URL: https://gamejoin.roblox.com/v1/join-game BODY: {\"placeId\":142823291}");
        ASSERT_TRUE(request) << method;
        EXPECT_EQ(PlaceLinkAfterFailedJoin(*request), std::nullopt) << method;
    }
    EXPECT_EQ(PlaceLinkAfterFailedJoin(GameEvent{.kind = GameEvent::Kind::kJoinRequest, .join_type = "server"}),
              std::nullopt);
}

}
}
