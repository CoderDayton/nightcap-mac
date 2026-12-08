// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_status.h"

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <vector>

namespace nightcap::session {
namespace {

std::string Page(const std::vector<std::string>& ids, const std::string& next) {
    std::string body = R"({"previousPageCursor":null,"nextPageCursor":)" +
                       (next.empty() ? "null" : "\"" + next + "\"") + R"(,"data":[)";
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (i > 0) body += ",";
        body += R"({"id":")" + ids[i] + R"(","maxPlayers":30,"playing":12,"fps":59.9,"ping":80})";
    }
    return body + "]}";
}

struct FakeServers {
    std::vector<std::string> pages{};
    std::vector<std::string> urls{};

    FetchText fetch() {
        return [this](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
            urls.push_back(url);
            if (urls.size() > pages.size()) return fail("HTTP 429");
            return pages[urls.size() - 1];
        };
    }
};

const std::atomic<bool> kGo{false};

TEST(ServerStatusTest, APageListsItsServersAndTheNextCursor) {
    const std::optional<ServerPage> page = ParseServerPage(Page({"a-1", "b-2"}, "abc+/="));
    ASSERT_TRUE(page);
    EXPECT_EQ(page->next_cursor, "abc+/=");
    EXPECT_EQ(page->servers.at("a-1"), (ServerStatus{ServerState::kOpen, 12, 30}));
    EXPECT_EQ(page->servers.size(), 2u);
    EXPECT_FALSE(ParseServerPage(R"({"errors":[{"code":0,"message":"Too many requests"}]})"));
    EXPECT_FALSE(ParseServerPage("<html>"));
    const std::optional<ServerPage> odd = ParseServerPage(Page({"a"}, "bad cursor&x=1"));
    ASSERT_TRUE(odd);
    EXPECT_TRUE(odd->cursor_unusable);
    EXPECT_TRUE(odd->next_cursor.empty());
    EXPECT_EQ(odd->servers.size(), 1u);
}

TEST(ServerStatusTest, TheCursorIsEscapedInTheNextUrl) {
    EXPECT_EQ(ServerPageUrl(7, ""),
              "https://games.roblox.com/v1/games/7/servers/Public?sortOrder=Desc&excludeFullGames=false&limit=100");
    EXPECT_TRUE(ServerPageUrl(7, "a+b/c=").ends_with("&cursor=a%2Bb%2Fc%3D"));
}

TEST(ServerStatusTest, AServerFoundOnALaterPageIsOpen) {
    FakeServers roblox{.pages = {Page({"x"}, "p2"), Page({"mine"}, "p3")}};
    const auto found = CheckServers(9, {"mine"}, roblox.fetch(), kGo);
    EXPECT_EQ(found.at("mine").state, ServerState::kOpen);
    EXPECT_EQ(roblox.urls.size(), 2u) << "stops once every server is found";
}

TEST(ServerStatusTest, AServerMissingFromEveryPageIsClosed) {
    FakeServers roblox{.pages = {Page({"x"}, "p2"), Page({"y"}, "")}};
    const auto found = CheckServers(9, {"gone", "y"}, roblox.fetch(), kGo);
    EXPECT_EQ(found.at("gone").state, ServerState::kClosed);
    EXPECT_EQ(found.at("y").state, ServerState::kOpen);
}

TEST(ServerStatusTest, ServersPastThePageLimitOrAFailedPageStayUnknown) {
    FakeServers busy{.pages = {Page({"x"}, "p2"), Page({"y"}, "p3"), Page({"z"}, "")}};
    EXPECT_TRUE(CheckServers(9, {"mine"}, busy.fetch(), kGo, 2).empty());
    EXPECT_EQ(busy.urls.size(), 2u);

    FakeServers limited{.pages = {Page({"x"}, "p2")}};
    EXPECT_TRUE(CheckServers(9, {"mine"}, limited.fetch(), kGo).empty());
}

TEST(ServerStatusTest, AnUnusableCursorKeepsThatPagesServersAndLeavesTheRestUnknown) {
    FakeServers roblox{.pages = {Page({"mine"}, "bad cursor&x=1")}};
    const auto found = CheckServers(9, {"mine", "other"}, roblox.fetch(), kGo);
    EXPECT_EQ(found.at("mine").state, ServerState::kOpen);
    EXPECT_FALSE(found.contains("other")) << "pages are left, so it isn't known to be closed";
    EXPECT_EQ(roblox.urls.size(), 1u);
}

TEST(ServerStatusTest, NothingIsFetchedWithoutServersOrOnceCancelled) {
    FakeServers roblox{.pages = {Page({}, "")}};
    EXPECT_TRUE(CheckServers(9, {}, roblox.fetch(), kGo).empty());
    const std::atomic<bool> stop{true};
    EXPECT_TRUE(CheckServers(9, {"mine"}, roblox.fetch(), stop).empty());
    EXPECT_TRUE(roblox.urls.empty());
}

}
}
