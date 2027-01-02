// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/session_stats.h"

#include <gtest/gtest.h>

namespace nightcap::session {
namespace {

constexpr std::int64_t kSecond = 1'000'000;

GameEvent Event(GameEvent::Kind kind, std::string address = {}, std::uint16_t port = 0) {
    GameEvent event;
    event.kind = kind;
    event.address = std::move(address);
    event.port = port;
    return event;
}

GameEvent Server(std::string address = "128.116.2.33") {
    return Event(GameEvent::Kind::kServer, std::move(address), 53358);
}

config::OverlaySettings All() {
    config::OverlaySettings settings;
    settings.location = settings.fps = settings.ping = true;
    return settings;
}

class SessionStatsTest : public ::testing::Test {
protected:
    void At(double seconds) { now_ = static_cast<std::int64_t>(seconds * kSecond); }

    std::int64_t now_ = 100 * kSecond;
    SessionStats stats_{[this] { return now_; }};
};

TEST_F(SessionStatsTest, ShowsNothingBeforeAGame) {
    const StatsView view = stats_.View(All());
    EXPECT_FALSE(view.in_game);
    EXPECT_FALSE(view.popup);
    EXPECT_FALSE(view.hud);
}

TEST_F(SessionStatsTest, EditModeShowsTheLastServerOutsideAGame) {
    EXPECT_EQ(stats_.View(All(), true).place, "Server location");
    stats_.SetLastPlace("Dallas, US");
    StatsView view = stats_.View(All(), true);
    EXPECT_EQ(view.place, "Dallas, US");
    EXPECT_EQ(view.ping, -1);
    EXPECT_FALSE(stats_.View(All()).popup);

    const std::optional<Join> join = stats_.OnGameEvent(Server());
    ASSERT_TRUE(join);
    EXPECT_EQ(stats_.View(All(), true).place, "Server location") << "not the last server's";
    stats_.OnPlace(join->generation, "Ashburn, US");
    stats_.OnPing(38);
    At(101);
    EXPECT_EQ(stats_.View(All(), true).ping, 38);
    stats_.OnGameEvent(Event(GameEvent::Kind::kLeft));
    stats_.SetLastPlace("Dallas, US");
    view = stats_.View(All(), true);
    EXPECT_EQ(view.place, "Ashburn, US");
    EXPECT_EQ(view.ping, 38);
    EXPECT_FALSE(stats_.View(All()).hud);

    stats_.OnGameEvent(Server("128.116.2.34"));
    EXPECT_EQ(stats_.View(All(), true).ping, -1);
}

TEST_F(SessionStatsTest, ShowsThePlaceForSixSecondsOnceItIsKnown) {
    At(100);
    const std::optional<Join> join = stats_.OnGameEvent(Server());
    ASSERT_TRUE(join);
    EXPECT_EQ(join->generation, 1U);
    At(101);
    EXPECT_TRUE(stats_.OnPlace(1, "Ashburn, US"));
    StatsView view = stats_.View(All());
    EXPECT_TRUE(view.popup);
    EXPECT_EQ(view.place, "Ashburn, US");
    At(106.9);
    EXPECT_TRUE(stats_.View(All()).popup);
    At(107.1);
    EXPECT_FALSE(stats_.View(All()).popup);
}

TEST_F(SessionStatsTest, ShowsAPlaceThatArrivesAfterThreeSeconds) {
    At(100);
    stats_.OnGameEvent(Server());
    At(103.5);
    EXPECT_FALSE(stats_.View(All()).popup);
    At(104);
    EXPECT_TRUE(stats_.OnPlace(1, "Frankfurt, DE"));
    EXPECT_TRUE(stats_.View(All()).popup);
    At(109.9);
    EXPECT_TRUE(stats_.View(All()).popup);
    At(110.1);
    EXPECT_FALSE(stats_.View(All()).popup);
}

TEST_F(SessionStatsTest, DropsAPlaceThatComesTooLateOrForAnotherServer) {
    At(100);
    stats_.OnGameEvent(Server());
    At(100 + SessionStats::kLatePlaceUs / static_cast<double>(kSecond) + 1);
    EXPECT_FALSE(stats_.OnPlace(1, "Ashburn, US"));
    stats_.OnGameEvent(Server("128.116.9.9"));
    EXPECT_FALSE(stats_.OnPlace(1, "Ashburn, US"));
    EXPECT_FALSE(stats_.OnPlace(2, ""));
    EXPECT_TRUE(stats_.OnPlace(2, "Paris, FR"));
    EXPECT_FALSE(stats_.OnPlace(2, "Paris, FR"));
}

TEST_F(SessionStatsTest, LeavingHidesEverythingAtOnce) {
    At(100);
    stats_.OnGameEvent(Server());
    stats_.OnPlace(1, "Ashburn, US");
    ASSERT_TRUE(stats_.View(All()).hud);
    stats_.OnGameEvent(Event(GameEvent::Kind::kLeft));
    const StatsView view = stats_.View(All());
    EXPECT_FALSE(view.in_game);
    EXPECT_FALSE(view.hud);
    EXPECT_FALSE(view.popup);
}

TEST_F(SessionStatsTest, ATeleportKeepsTheHudAndAnnouncesTheNewServer) {
    At(100);
    stats_.OnGameEvent(Server());
    stats_.OnGameEvent(Event(GameEvent::Kind::kPlaying));
    stats_.OnPing(40);
    At(150);
    stats_.OnGameEvent(Event(GameEvent::Kind::kJoining));
    EXPECT_TRUE(stats_.View(All()).hud);
    const std::optional<Join> join = stats_.OnGameEvent(Server("128.116.40.2"));
    ASSERT_TRUE(join);
    EXPECT_EQ(join->generation, 2U);
    EXPECT_EQ(join->server.AddressText(), "128.116.40.2");
    const StatsView view = stats_.View(All());
    EXPECT_TRUE(view.hud);
    EXPECT_EQ(view.ping, -1);
    EXPECT_TRUE(stats_.waiting_for_place());
}

TEST_F(SessionStatsTest, IgnoresAServerLineWithoutAnAddress) {
    EXPECT_FALSE(stats_.OnGameEvent(Event(GameEvent::Kind::kServer, "nonsense", 5)));
    EXPECT_FALSE(stats_.View(All()).in_game);
}

TEST_F(SessionStatsTest, CountsFramesOverEachSecond) {
    At(100);
    stats_.OnGameEvent(Server());
    stats_.OnFrames(1000, 1000);
    At(100.5);
    stats_.OnFrames(1030, 1000);
    EXPECT_EQ(stats_.View(All()).fps, -1);
    At(101);
    stats_.OnFrames(1060, 1000);
    EXPECT_EQ(stats_.View(All()).fps, 60);
    config::OverlaySettings no_fps = All();
    no_fps.fps = false;
    EXPECT_EQ(stats_.View(no_fps).fps, -1);
}

TEST_F(SessionStatsTest, UpdatesTheShownPingTwiceASecondByDefault) {
    At(100);
    stats_.OnGameEvent(Server());
    stats_.OnPing(40);
    EXPECT_EQ(stats_.View(All()).ping, 40);
    At(100.2);
    stats_.OnPing(55);
    EXPECT_EQ(stats_.View(All()).ping, 40);
    At(100.6);
    EXPECT_EQ(stats_.View(All()).ping, 55);
}

TEST_F(SessionStatsTest, FrameRateAndPingEachFollowTheChosenInterval) {
    config::OverlaySettings settings = All();
    settings.update_interval_ms = 250;
    At(100);
    stats_.OnGameEvent(Server());
    stats_.OnFrames(1000, settings.update_interval_ms);
    stats_.OnPing(40);
    EXPECT_EQ(stats_.View(settings).ping, 40);
    At(100.25);
    stats_.OnFrames(1015, settings.update_interval_ms);
    stats_.OnPing(55);
    StatsView view = stats_.View(settings);
    EXPECT_EQ(view.fps, 60);
    EXPECT_EQ(view.ping, 55);

    settings.update_interval_ms = 4000;
    At(103);
    stats_.OnFrames(1100, settings.update_interval_ms);
    stats_.OnPing(70);
    view = stats_.View(settings);
    EXPECT_EQ(view.fps, 60);
    EXPECT_EQ(view.ping, 55);
    At(104.25);
    stats_.OnFrames(1135, settings.update_interval_ms);
    view = stats_.View(settings);
    EXPECT_EQ(view.fps, 30);
    EXPECT_EQ(view.ping, 70);
}

TEST_F(SessionStatsTest, ALostConnectionKeepsTheHudUntilTheGameIsLeft) {
    At(100);
    stats_.OnGameEvent(Server());
    stats_.OnPing(40);
    EXPECT_EQ(stats_.View(All()).ping, 40);
    At(160);
    stats_.OnPing(std::nullopt);
    EXPECT_TRUE(stats_.View(All()).hud);
    EXPECT_EQ(stats_.View(All()).ping, -1);
    At(170);
    stats_.OnPing(55);
    EXPECT_EQ(stats_.View(All()).ping, 55);
    GameEvent left;
    left.kind = GameEvent::Kind::kLeft;
    stats_.OnGameEvent(left);
    EXPECT_FALSE(stats_.View(All()).hud);
}

TEST_F(SessionStatsTest, LogsTheStatsEveryThirtySecondsInGame) {
    At(100);
    stats_.OnGameEvent(Server());
    EXPECT_FALSE(stats_.View(All()).log_line);
    At(131);
    const StatsView view = stats_.View(All());
    ASSERT_TRUE(view.log_line);
    EXPECT_EQ(*view.log_line, "  [server-info] ping=-1 ms fps=-1");
    At(140);
    EXPECT_FALSE(stats_.View(All()).log_line);
}

TEST_F(SessionStatsTest, ShowsOnlyWhatTheSettingsAskFor) {
    At(100);
    stats_.OnGameEvent(Server());
    stats_.OnPlace(1, "Ashburn, US");
    config::OverlaySettings location_only;
    location_only.location = true;
    StatsView view = stats_.View(location_only);
    EXPECT_TRUE(view.popup);
    EXPECT_FALSE(view.hud);
    config::OverlaySettings hud_only;
    hud_only.ping = true;
    view = stats_.View(hud_only);
    EXPECT_FALSE(view.popup);
    EXPECT_TRUE(view.hud);
}

}
TEST(SessionStatsPlace, ShowsAgainOnlyWhileInThatServer) {
    std::int64_t now = 0;
    SessionStats stats{[&now] { return now; }};
    config::OverlaySettings settings;
    settings.location = true;
    EXPECT_FALSE(stats.ShowPlace()) << "no server yet";
    GameEvent joined;
    joined.kind = GameEvent::Kind::kServer;
    joined.address = "128.116.1.1";
    joined.port = 53640;
    const std::optional<Join> join = stats.OnGameEvent(joined);
    ASSERT_TRUE(join);
    EXPECT_FALSE(stats.ShowPlace()) << "its place is not known";
    ASSERT_TRUE(stats.OnPlace(join->generation, "Manila, PH"));
    now += SessionStats::kNoticeUs;
    EXPECT_FALSE(stats.View(settings).popup);
    EXPECT_TRUE(stats.ShowPlace());
    EXPECT_TRUE(stats.View(settings).popup);
    EXPECT_EQ(stats.View(settings).place, "Manila, PH");
    GameEvent left;
    left.kind = GameEvent::Kind::kLeft;
    stats.OnGameEvent(left);
    EXPECT_FALSE(stats.ShowPlace()) << "the server was left";
}
}
