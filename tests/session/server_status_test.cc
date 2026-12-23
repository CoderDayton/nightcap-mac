// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_status.h"

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <vector>

namespace nightcap::session {
namespace {

struct FakeJoin {
    std::vector<SignedInReply> replies{};
    std::vector<std::string> urls{};
    std::vector<std::string> bodies{};
    std::vector<std::string> tokens{};

    PostSignedIn post() {
        return [this](const std::string& url, const std::string& body, const std::string& token,
                      const std::atomic<bool>&) -> Result<SignedInReply> {
            urls.push_back(url);
            bodies.push_back(body);
            tokens.push_back(token);
            if (urls.size() > replies.size()) return fail("offline");
            return replies[urls.size() - 1];
        };
    }
};

const std::atomic<bool> kGo{false};

bool Up(FakeJoin& roblox) { return ServerIsUp(7, "aaaa-1111", roblox.post(), kGo); }

TEST(ServerStatusTest, OneRequestNamesTheServerAndStatusTwoMeansItIsUp) {
    FakeJoin roblox{.replies = {{200, R"({"status":2,"joinScript":{}})", ""}}};
    EXPECT_TRUE(Up(roblox));
    ASSERT_EQ(roblox.urls.size(), 1u);
    EXPECT_EQ(roblox.urls[0], kJoinServerUrl);
    EXPECT_EQ(roblox.bodies[0],
              R"({"gameId":"aaaa-1111","gameJoinAttemptId":"aaaa-1111","isTeleport":false,"placeId":7})");
}

TEST(ServerStatusTest, AFullServerIsStillUp) {
    for (const char* status : {"6", "22"}) {
        FakeJoin roblox{.replies = {{200, std::string(R"({"status":)") + status + "}", ""}}};
        EXPECT_TRUE(Up(roblox)) << status;
    }
}

TEST(ServerStatusTest, AnyOtherAnswerOrNoneMeansItIsGone) {
    for (const SignedInReply& reply :
         {SignedInReply{200, R"({"status":0})", ""}, SignedInReply{200, R"({"status":5})", ""},
          SignedInReply{200, R"({"status":"2"})", ""}, SignedInReply{401, "", ""}, SignedInReply{429, "", ""},
          SignedInReply{200, "<html>", ""}, SignedInReply{200, "{}", ""}}) {
        FakeJoin roblox{.replies = {reply}};
        EXPECT_FALSE(Up(roblox)) << reply.status << reply.body;
    }
    FakeJoin offline;
    EXPECT_FALSE(Up(offline));
}

TEST(ServerStatusTest, ARefusedTokenIsRetriedOnceWithTheNewOne) {
    FakeJoin roblox{.replies = {{403, "", "fresh"}, {200, R"({"status":2})", ""}}};
    EXPECT_TRUE(Up(roblox));
    ASSERT_EQ(roblox.tokens.size(), 2u);
    EXPECT_EQ(roblox.tokens[1], "fresh");
}

}
}
