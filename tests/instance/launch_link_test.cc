// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/launch_link.h"

#include <gtest/gtest.h>

#include <string>

namespace nightcap::instance {
namespace {

TEST(LaunchLinkTest, AnEditLinkNamesItsPlace) {
    const auto place = studio_edit_place(
        "roblox-studio:1+launchmode:edit+task:EditPlace+placeId:95206881+universeId:28220420+gameinfo:SECRET");
    ASSERT_TRUE(place);
    EXPECT_EQ(place->place_id, 95206881);
    EXPECT_EQ(place->universe_id, 28220420);
    EXPECT_EQ(studio_edit_link(*place),
              "roblox-studio:1+launchmode:edit+task:EditPlace+placeId:95206881+universeId:28220420");
    EXPECT_TRUE(opens_in_studio(studio_edit_link(*place)));
    EXPECT_FALSE(opens_in_studio("roblox-studio:1"));
    EXPECT_FALSE(studio_edit_place("roblox-studio:1+placeId:1"));
    EXPECT_FALSE(studio_edit_place("roblox-studio:1+placeId:0+universeId:2"));
    EXPECT_FALSE(studio_edit_place("roblox-studio:1+placeId:1x+universeId:2"));
    EXPECT_FALSE(studio_edit_place("roblox-studio:1+task:Other+placeId:1+universeId:2"));
    EXPECT_FALSE(is_studio_edit_link("roblox-studio-auth:/?code=c"));
    EXPECT_EQ(redact_launch_links("got roblox-studio:1+gameinfo:SECRET end"), "got roblox-studio:[redacted] end");
}

TEST(LaunchLink, ASignInsPageAndItsAnswerShareAKey) {
    const std::string page =
        "https://authorize.roblox.com/?client_id=7&state=aB3%2B9_x%3D%3D&redirect_uri=roblox-studio-auth:/"
        "&scope=openid";
    const std::string key = studio_sign_in_key(page);
    EXPECT_EQ(key.size(), 9u);
    EXPECT_EQ(studio_sign_in_key("roblox-studio-auth:/?code=c&state=aB3+9_x=="), key);
    EXPECT_EQ(studio_sign_in_key("roblox-studio-auth:/?state=aB3%2b9_x%3d%3d&code=c#end"), key);
    EXPECT_NE(studio_sign_in_key("roblox-studio-auth:/?code=c&state=aB3+9_y=="), key);
    EXPECT_EQ(studio_sign_in_key("roblox-studio-auth:/?code=c"), "");
    EXPECT_EQ(studio_sign_in_key("roblox-studio-auth:/?code=c&state="), "");
    EXPECT_EQ(studio_sign_in_key("roblox-studio-auth:/?code=c&oldstate=abc"), "");
}

TEST(LaunchLinkTest, StudiosSignInIsItsOwnKindAndStaysOutOfLogs) {
    EXPECT_TRUE(is_studio_sign_in_link("roblox-studio-auth:/?code=c&state=s"));
    EXPECT_FALSE(is_studio_sign_in_link("roblox-studio-auth:/?code=c\n"));
    EXPECT_FALSE(is_studio_sign_in_link("roblox-player:1"));
    EXPECT_FALSE(is_roblox_launch_link("roblox-studio-auth:/?code=c"));
    EXPECT_EQ(redact_launch_links("got roblox-studio-auth:/?code=SECRET end"), "got roblox-studio-auth:[redacted] end");
}

TEST(LaunchLinkTest, AcceptsRobloxLinks) {
    EXPECT_TRUE(is_roblox_launch_link("roblox-player:1+launchmode:play+gameinfo:abc"));
    EXPECT_TRUE(is_roblox_launch_link("roblox://placeId=1"));
    EXPECT_TRUE(is_roblox_launch_link("ROBLOX-PLAYER:1"));
    EXPECT_TRUE(is_roblox_launch_link("Roblox:x"));
}

TEST(LaunchLinkTest, RejectsOtherText) {
    EXPECT_FALSE(is_roblox_launch_link(""));
    EXPECT_FALSE(is_roblox_launch_link("https://roblox.com"));
    EXPECT_FALSE(is_roblox_launch_link("roblox"));
    EXPECT_FALSE(is_roblox_launch_link("xroblox:1"));
    EXPECT_FALSE(is_roblox_launch_link(" roblox:1"));
    EXPECT_FALSE(is_roblox_launch_link("--launch-uri"));
}

TEST(LaunchLinkTest, RejectsControlBytes) {
    EXPECT_FALSE(is_roblox_launch_link("roblox:a\nb"));
    EXPECT_FALSE(is_roblox_launch_link("roblox:a\tb"));
    EXPECT_FALSE(is_roblox_launch_link("roblox:a\x7f"));
    EXPECT_FALSE(is_roblox_launch_link(std::string("roblox:a\0b", 10)));
    EXPECT_TRUE(is_roblox_launch_link("roblox:a b\x80"));
}

TEST(LaunchLinkTest, EnforcesTheSizeLimit) {
    const std::string prefix = "roblox:";
    EXPECT_TRUE(is_roblox_launch_link(prefix + std::string(kMaximumLaunchLinkBytes - prefix.size(), 'a')));
    EXPECT_FALSE(is_roblox_launch_link(prefix + std::string(kMaximumLaunchLinkBytes - prefix.size() + 1, 'a')));
}

TEST(LaunchLinkTest, RedactsLinkValues) {
    EXPECT_EQ(redact_launch_links("open roblox-player:1+ticket:SECRET now"), "open roblox-player:[redacted] now");
    EXPECT_EQ(redact_launch_links("roblox://placeId=5"), "roblox:[redacted]");
    EXPECT_EQ(redact_launch_links("ROBLOX:abc"), "ROBLOX:[redacted]");
    EXPECT_EQ(redact_launch_links("x gameinfo:TICKET+y"), "x gameinfo:[redacted]");
}

TEST(LaunchLinkTest, RedactsAJoinTicketToTheEndOfItsJsonString) {
    EXPECT_EQ(
        redact_launch_links(
            R"({"joinScriptUrl":"https://a/Join.ashx?ticketVersion=2&ticket={\"UserId\"%3a1%2c\"UserName\"%3a\"me\"}&x=1","next":1})"),
        R"({"joinScriptUrl":"https://a/Join.ashx?ticketVersion=2&ticket=[redacted]","next":1})");
    EXPECT_EQ(redact_launch_links("Join.ashx?ticket=abc def"), "Join.ashx?ticket=[redacted] def");
    EXPECT_EQ(redact_launch_links("ticketVersion=2 noticket=1"), "ticketVersion=2 noticket=1");
}

TEST(LaunchLinkTest, RedactionNeedsAWordBoundary) {
    EXPECT_EQ(redact_launch_links("xroblox:abc"), "xroblox:abc");
    EXPECT_EQ(redact_launch_links("9gameinfo:abc"), "9gameinfo:abc");
    EXPECT_EQ(redact_launch_links("-roblox:abc"), "-roblox:[redacted]");
    EXPECT_EQ(redact_launch_links("roblox-player:1+gameinfo:abc"), "roblox-player:[redacted]");
}

TEST(LaunchLinkTest, RedactionStopsAtQuotesAndControlBytes) {
    EXPECT_EQ(redact_launch_links("\"roblox:abc\" 'roblox:def' <roblox:g> `roblox:h`"),
              "\"roblox:[redacted]\" 'roblox:[redacted]' <roblox:[redacted]> `roblox:[redacted]`");
    EXPECT_EQ(redact_launch_links("roblox:abc\nnext"), "roblox:[redacted]\nnext");
    EXPECT_EQ(redact_launch_links("roblox:abc\x7fnext"), "roblox:[redacted]\x7fnext");
}

TEST(LaunchLinkTest, EmptyValuesAndOtherTextAreKept) {
    EXPECT_EQ(redact_launch_links("roblox: and gameinfo:\"x\""), "roblox: and gameinfo:\"x\"");
    EXPECT_EQ(redact_launch_links("nothing to see"), "nothing to see");
    EXPECT_EQ(redact_launch_links(""), "");
}

}
}
