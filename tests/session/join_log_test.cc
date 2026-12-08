// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/join_log.h"

#include <gtest/gtest.h>

#include <chrono>
#include <string>

namespace nightcap::session {
namespace {

using namespace std::chrono_literals;
using Kind = GameEvent::Kind;

const JoinLog::Clock::time_point kStart{};

GameEvent request(std::string type, std::int64_t place = 0) {
    GameEvent event{.kind = Kind::kJoinRequest, .place_id = place, .public_server = true};
    event.join_type = std::move(type);
    return event;
}
GameEvent joining(std::string job, std::int64_t place) {
    return {.kind = Kind::kJoining, .place_id = place, .job_id = std::move(job), .address = "10.190.0.4"};
}
GameEvent playing(double seconds) {
    GameEvent event{.kind = Kind::kPlaying};
    event.join_seconds = seconds;
    return event;
}
GameEvent server(std::string address, std::uint16_t port) {
    return {.kind = Kind::kServer, .address = std::move(address), .port = port};
}
GameEvent failed(std::string reason) {
    GameEvent event{.kind = Kind::kJoinFailed};
    event.reason = std::move(reason);
    return event;
}

TEST(JoinLog, AWebviewJoinIsOneLineOnceTheServerIsKnown) {
    JoinLog log;
    log.NoteLink("webview", kStart);
    EXPECT_FALSE(log.On(request("server", 142823291), kStart + 2s));
    EXPECT_FALSE(log.On(joining("6ad72280-fc2b-4b51-adfe-f68228a584de", 142823291), kStart + 3s));
    EXPECT_FALSE(log.On(playing(0.376), kStart + 4s));
    EXPECT_EQ(
        log.On(server("128.116.56.20", 50392), kStart + 4s),
        "[join] place_id=142823291 job_id=6ad72280-fc2b-4b51-adfe-f68228a584de type=server from=webview result=ok "
        "time=0.38s server=128.116.56.x:50392");
    EXPECT_FALSE(log.On(server("128.116.56.20", 50392), kStart + 5s)) << "a second server line is not another join";
    EXPECT_FALSE(log.On({.kind = Kind::kLeft}, kStart + 9s));
}

TEST(JoinLog, AFailedJoinSaysWhy) {
    JoinLog log;
    EXPECT_FALSE(log.On(request("follow", 5), kStart));
    EXPECT_EQ(
        log.On(failed("Followed user has left the \"experience\""), kStart + 1s),
        "[join] place_id=5 type=follow from=app result=failed reason=\"Followed user has left the 'experience'\"");
    EXPECT_EQ(log.On(failed(""), kStart + 2s), "[join] from=app result=failed")
        << "a failure with no request still counts";
}

TEST(JoinLog, OnlyARecentLinkIsTheOrigin) {
    JoinLog log;
    log.NoteLink("link", kStart);
    log.On(request("public", 7), kStart + 61s);
    EXPECT_EQ(log.On(failed("x"), kStart + 62s), "[join] place_id=7 type=public from=app result=failed reason=\"x\"");

    log.NoteLink("client", kStart + 100s);
    log.On(request("public", 7), kStart + 101s);
    EXPECT_EQ(log.On(failed("x"), kStart + 102s),
              "[join] place_id=7 type=public from=client result=failed reason=\"x\"");
    log.On(request("public", 7), kStart + 103s);
    EXPECT_EQ(log.On(failed("x"), kStart + 104s), "[join] place_id=7 type=public from=app result=failed reason=\"x\"")
        << "a link starts one join";
}

TEST(JoinLog, ATeleportComesFromTheGameAndLeavesTheLinkForTheNextJoin) {
    JoinLog log;
    log.NoteLink("webview", kStart);
    log.On(request("teleport"), kStart + 1s);
    EXPECT_EQ(log.On(failed("full"), kStart + 2s), "[join] type=teleport from=game result=failed reason=\"full\"");
    log.On(request("public", 9), kStart + 3s);
    EXPECT_EQ(log.On(failed("full"), kStart + 4s),
              "[join] place_id=9 type=public from=webview result=failed reason=\"full\"");
}

TEST(JoinLog, LeavingTheOldServerDoesNotEndATeleport) {
    JoinLog log;
    log.On(request("teleport-reserved", 6839171747), kStart);
    EXPECT_FALSE(log.On({.kind = Kind::kLeft}, kStart + 1s));
    log.On(joining("c28e", 6839171747), kStart + 2s);
    log.On(playing(0.5), kStart + 3s);
    EXPECT_EQ(log.On(server("128.116.21.9", 58271), kStart + 3s),
              "[join] place_id=6839171747 job_id=c28e type=teleport-reserved from=game result=ok time=0.50s "
              "server=128.116.21.x:58271");
}

TEST(JoinLog, AJoinThatEndsBeforeItsServerLineStillReports) {
    JoinLog log;
    log.On(joining("abc", 3), kStart);
    log.On(playing(1.5), kStart + 1s);
    EXPECT_EQ(log.On({.kind = Kind::kLeft}, kStart + 2s), "[join] place_id=3 job_id=abc from=app result=ok time=1.50s");

    log.On(request("public", 4), kStart + 3s);
    EXPECT_EQ(log.On(request("public", 5), kStart + 4s), "[join] place_id=4 type=public from=app result=no-answer");
    log.On(joining("def", 5), kStart + 5s);
    EXPECT_EQ(log.On({.kind = Kind::kLeft}, kStart + 6s),
              "[join] place_id=5 job_id=def type=public from=app result=left-early");
}

TEST(JoinLog, ALongReasonIsCutAndControlBytesAreDropped) {
    JoinLog log;
    log.On(request("public", 1), kStart);
    const auto line = log.On(failed("a\tb\nc" + std::string(400, 'z')), kStart);
    ASSERT_TRUE(line);
    EXPECT_NE(line->find("reason=\"a b c"), std::string::npos) << *line;
    EXPECT_LT(line->size(), 300u);
}

}
}
