// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/webview/roblox_url.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <random>
#include <regex>
#include <string>
#include <vector>

namespace nightcap::webview {
namespace {

TEST(RobloxUrlTest, AcceptsOnlyHttpsRobloxOrigins) {
    for (const std::string& url : std::vector<std::string>{
             "https://www.roblox.com/login?returnUrl=%2F", "https://authorize.roblox.com/",
             "https://www.roblox.com/login?" + std::string(8192, 'q'), "https://roblox.com",
             "HTTPS://WWW.Roblox.COM:443/home"}) {
        EXPECT_TRUE(validate_host_url(url)) << url;
    }
    const std::array<std::pair<std::string, std::string>, 13> rejects{{
        {"http://www.roblox.com/", "HTTPS on roblox.com"},
        {"https://evilroblox.com/", "HTTPS on roblox.com"},
        {"https://roblox.com.example.org/", "HTTPS on roblox.com"},
        {"https://user:pass@www.roblox.com/", "user information"},
        {"https://www.roblox.com:444/", "default HTTPS port"},
        {"https://www.roblox.com:4x/", "invalid port"},
        {"https://www.roblox.com/a\nb", "control bytes"},
        {"https://www.roblox.com/games/../login", "unsafe path"},
        {"https://www.roblox.com/%2e%2e/login", "unsafe path"},
        {"https://www.roblox.com/a%2Fb", "unsafe path"},
        {"https://www.roblox.com/a%5cb", "unsafe path"},
        {"https://www.roblox.com/" + std::string(kMaxUrlBytes, 'a'), "oversized"},
        {"https:www.roblox.com", "malformed"},
    }};
    for (const auto& [url, reason] : rejects) {
        const auto result = validate_host_url(url);
        ASSERT_FALSE(result) << url;
        EXPECT_NE(result.error().message.find(reason), std::string::npos) << url << ": " << result.error().message;
    }
    EXPECT_NE(validate_host_url("https://example.org/login").error().message.find("roblox.com"), std::string::npos);
}

TEST(RobloxUrlTest, NormalizesInternalRoutesToTheFixedOrigin) {
    EXPECT_EQ(normalize_host_url("www:upgrades/robux?ctx=nav").value(),
              "https://www.roblox.com/upgrades/robux?ctx=nav");
    EXPECT_EQ(normalize_host_url("https://www.roblox.com/home").value(), "https://www.roblox.com/home");
    EXPECT_FALSE(normalize_host_url("www:"));
    EXPECT_FALSE(normalize_host_url("www:/evil.com"));
    EXPECT_FALSE(normalize_host_url("www:../x"));
    EXPECT_FALSE(normalize_host_url(""));
}

TEST(RobloxUrlTest, InPageNavigationAllowsAnyTlsHostAndPrivilegesRoblox) {
    for (const char* uri : {"about:blank", "about:srcdoc", "about:blank#frag", "about:blank?x"}) {
        EXPECT_EQ(classify_navigation(uri), PageAccess::kAllowed) << uri;
    }
    for (const char* uri : {"https://client-api.arkoselabs.com/fc/gt2", "https://example.org:443/"}) {
        EXPECT_EQ(classify_navigation(uri), PageAccess::kAllowed) << uri;
    }
    for (const char* uri :
         {"https://www.roblox.com/home", "HTTPS://Roblox.COM/", "https://arkoselabs.roblox.com/v2/x"}) {
        EXPECT_EQ(classify_navigation(uri), PageAccess::kPrivileged) << uri;
    }
    for (const char* uri :
         {"about:blankx", "about:config", "about:srcdoc#x", "http://www.roblox.com/", "https://u@www.roblox.com/",
          "https://www.roblox.com:8443/", "file:///etc/passwd", "javascript:alert(1)", "https:///path", "",
          "data:text/html,x", "https://www.roblox.com.evil.org/"}) {
        EXPECT_NE(classify_navigation(uri), PageAccess::kPrivileged) << uri;
    }
    for (const char* uri :
         {"about:blankx", "about:config", "http://www.roblox.com/", "https://u@www.roblox.com/",
          "https://www.roblox.com:8443/", "file:///etc/passwd", "javascript:alert(1)", "https:///path", ""}) {
        EXPECT_EQ(classify_navigation(uri), PageAccess::kBlocked) << uri;
    }
}

std::string player_link(std::string_view launcher_query) {
    std::string encoded;
    for (char c : launcher_query) {
        if (c == '=')
            encoded += "%3D";
        else if (c == '&')
            encoded += "%26";
        else
            encoded.push_back(c);
    }
    return "roblox-player:1+launchmode:play+gameinfo:TICKET+launchtime:1795759290217+placelauncherurl:"
           "https%3A%2F%2Fwww.roblox.com%2FGame%2FPlaceLauncher.ashx%3F" +
           encoded + "+browsertrackerid:17945+robloxLocale:en_us+gameLocale:en_us+channel:+LaunchExp:InApp";
}

// The running client joins in place only for roblox:// deeplinks; a roblox-player link makes it relaunch.
TEST(RobloxUrlTest, JoinLinksBecomeInAppDeeplinks) {
    constexpr const char* kJob = "0a1b2c3d-1111-2222-3333-444455556666";
    constexpr const char* kAttempt = "9f0e1d2c-3b4a-5968-7a8b-9c0d1e2f3a4b";
    const std::pair<std::string, std::string> cases[] = {
        {"request=RequestGameJob&browserTrackerId=17945&placeId=6325043396&gameId=" + std::string(kJob) +
             "&isPlayTogetherGame=false&joinAttemptId=" + kAttempt + "&joinAttemptOrigin=publicServerListJoin",
         "roblox://experiences/start?placeId=6325043396&gameInstanceId=" + std::string(kJob) +
             "&joinAttemptId=" + kAttempt + "&joinAttemptOrigin=publicServerListJoin"},
        {"request=RequestGame&placeId=1818&isPlayTogetherGame=false", "roblox://experiences/start?placeId=1818"},
        {"request=RequestPrivateGame&placeId=1818&linkCode=12345678901234567890",
         "roblox://experiences/start?placeId=1818&linkCode=12345678901234567890"},
        {"request=RequestPrivateGame&placeId=1818&accessCode=ab-12",
         "roblox://experiences/start?placeId=1818&accessCode=ab-12"},
        {"request=RequestPrivateGame&browserTrackerId=17945&placeId=113882854711551&accessCode=" + std::string(kJob) +
             "&linkCode=&joinAttemptId=" + kAttempt + "&joinAttemptOrigin=privateServerListJoin",
         "roblox://experiences/start?placeId=113882854711551&accessCode=" + std::string(kJob) +
             "&joinAttemptId=" + kAttempt + "&joinAttemptOrigin=privateServerListJoin"},
        {"request=RequestFollowUser&userId=156", "roblox://experiences/start?userId=156"},
        {"request=RequestGame&placeId=1818&launchData=a%2520b",
         "roblox://experiences/start?placeId=1818&launchData=a%20b"},
    };
    for (const auto& [query, deeplink] : cases) EXPECT_EQ(in_app_join_link(player_link(query)), deeplink) << query;

    EXPECT_EQ(in_app_join_link("roblox://experiences/start?placeId=1"), "roblox://experiences/start?placeId=1");
    for (const std::string& kept :
         {player_link("request=RequestPlayTogetherGame&conversationId=7"), player_link("request=RequestGame"),
          player_link("request=RequestGameJob&placeId=1"), player_link("request=RequestPrivateGame&placeId=1"),
          player_link("request=RequestPrivateGame&placeId=1&accessCode=&linkCode="),
          player_link("request=RequestFollowUser"), player_link("request=RequestGame&placeId=1x"),
          player_link("request=RequestGame&placeId=1&placeId=2"),
          player_link("request=RequestGameJob&placeId=1&gameId=a.b"), std::string("roblox-player:1+launchmode:play"),
          std::string("https://www.roblox.com/")}) {
        EXPECT_EQ(in_app_join_link(kept), std::nullopt) << kept;
    }
}

TEST(RobloxUrlTest, LaunchLinksAreTheGamesAndNeverPages) {
    for (const char* uri :
         {"roblox-player:1+launchmode:play+gameinfo:abc+placelauncherurl:https%3A%2F%2Fx", "ROBLOX-PLAYER:1",
          "roblox://experiences/start?placeId=1", "Roblox://navigation/home"}) {
        EXPECT_TRUE(is_launch_link(uri)) << uri;
        EXPECT_EQ(classify_navigation(uri), PageAccess::kBlocked) << uri;
    }
    for (const char* uri :
         {"roblox-studio:1", "robloxmobile://x", "roblox-player", "xroblox:1", "https://www.roblox.com/", "",
          "javascript:roblox:1"}) {
        EXPECT_FALSE(is_launch_link(uri)) << uri;
    }
    EXPECT_FALSE(is_launch_link("roblox-player:1\n2"));
    EXPECT_FALSE(is_launch_link("roblox-player:1\x7f"));
    EXPECT_TRUE(is_launch_link("roblox:" + std::string(kMaxUrlBytes - 7, 'a')));
    EXPECT_FALSE(is_launch_link("roblox:" + std::string(kMaxUrlBytes - 6, 'a')));
}

TEST(RobloxUrlTest, StudioMessagesAreTheOnesStudioReads) {
    EXPECT_TRUE(is_studio_message("https://studiomsgbus.rbx.com/message?msg0=%7B%7D"));
    EXPECT_TRUE(is_studio_message("https://StudioMsgBus.rbx.com/message"));
    for (const char* uri :
         {"http://studiomsgbus.rbx.com/message", "https://studiomsgbus.rbx.com/",
          "https://studiomsgbus.rbx.com/messages", "https://a@studiomsgbus.rbx.com/message",
          "https://studiomsgbus.rbx.com:8443/message", "https://studiomsgbus.rbx.com.example/message",
          "https://www.roblox.com/message", ""}) {
        EXPECT_FALSE(is_studio_message(uri)) << uri;
    }
}

TEST(RobloxUrlTest, EssentialResourcesAndTheHttpErrorRule) {
    for (const char* uri :
         {"https://css.rbxcdn.com/a.css", "https://js.rbxcdn.com/b.js", "https://apis.rbxcdn.com/captcha/v1/metadata",
          "https://arkoselabs.roblox.com/v2/api.js", "https://arkoselabs.roblox.com/fc/gt2/public_key/x"}) {
        EXPECT_TRUE(is_essential_resource(uri)) << uri;
    }
    for (const char* uri :
         {"https://apis.rbxcdn.com/captcha/v1/metadata/x", "https://tr.rbxcdn.com/a.png",
          "https://arkoselabs.roblox.com/cdn/x", "http://css.rbxcdn.com/a.css", "https://ecsv2.roblox.com/e"}) {
        EXPECT_FALSE(is_essential_resource(uri)) << uri;
    }
    EXPECT_TRUE(http_error_hides_page("https://css.rbxcdn.com/a.css"));
    EXPECT_TRUE(http_error_hides_page("https://arkoselabs.roblox.com/v2/api.js"));
    EXPECT_FALSE(http_error_hides_page("https://arkoselabs.roblox.com/fc/gt2/public_key/x"));
    EXPECT_FALSE(http_error_hides_page("https://www.roblox.com/home"));
    EXPECT_TRUE(retries_interrupted_resource("https://js.rbxcdn.com/b.js"));
    EXPECT_TRUE(retries_interrupted_resource("https://apis.rbxcdn.com/captcha/v1/metadata"));
    EXPECT_FALSE(retries_interrupted_resource("https://arkoselabs.roblox.com/fc/gt2"));
    EXPECT_TRUE(is_challenge_page("https://www.roblox.com/challenge/x?y=1"));
    EXPECT_FALSE(is_challenge_page("https://web.roblox.com/challenge/x"));
    EXPECT_FALSE(is_challenge_page("https://www.roblox.com/challenges"));
}

TEST(RobloxUrlTest, LogsKeepSchemeHostAndPathOnly) {
    EXPECT_EQ(log_url("https://www.roblox.com/login?ticket=secret#frag"),
              "scheme=https host=www.roblox.com path=/login");
    EXPECT_EQ(log_path("https://www.roblox.com"), "/");
    EXPECT_EQ(log_path("not a url"), "none");
    EXPECT_EQ(log_path(""), "none");
    EXPECT_EQ(log_url("about:blank"), "scheme=about host=none path=blank");
    EXPECT_EQ(log_token("", "fallback"), "fallback");
    EXPECT_EQ(log_token("a b\x01\xff"), "a?b??");
    EXPECT_EQ(log_token(std::string(500, 'x')).size(), kMaxLogTokenBytes);
}

bool reference_valid(const std::string& url) {
    if (url.empty() || url.size() > kMaxUrlBytes) return false;
    for (char c : url) {
        const auto b = static_cast<unsigned char>(c);
        if (b < 0x21 || b > 0x7E) return false;
    }
    static const std::regex shape(
        R"(^[Hh][Tt][Tt][Pp][Ss]://([A-Za-z0-9.-]+)(:(443|0443|00443))?(/[^?#]*)?(\?[^#]*)?(#.*)?$)");
    std::smatch match;
    if (!std::regex_match(url, match, shape)) return false;
    std::string host = match[1].str();
    std::transform(host.begin(), host.end(), host.begin(), [](char c) { return static_cast<char>(std::tolower(c)); });
    if (host.starts_with('.') || host.find("..") != std::string::npos) return false;
    if (host != "roblox.com" && !(host.size() > 11 && host.ends_with(".roblox.com"))) return false;
    const std::string path = match[4].str();
    static const std::regex bad_escape(R"(%(?![0-9A-Fa-f]{2})|%2[fF]|%5[cC]|\\)");
    if (std::regex_search(path, bad_escape)) return false;
    std::string decoded;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (path[i] == '%') {
            decoded.push_back(static_cast<char>(std::stoi(path.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            decoded.push_back(path[i]);
        }
    }
    for (char c : decoded) {
        const auto b = static_cast<unsigned char>(c);
        if (b < 0x20 || b == 0x7F || c == '\\') return false;
    }
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = decoded.find('/', start);
        const std::string segment = decoded.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (segment == "." || segment == "..") return false;
        if (end == std::string::npos) return true;
        start = end + 1;
    }
}

std::string pick(std::mt19937& random, std::initializer_list<const char*> options) {
    std::uniform_int_distribution<std::size_t> index(0, options.size() - 1);
    return *(options.begin() + index(random));
}

TEST(RobloxUrlTest, ValidationAgreesWithAReferenceOnASeededCorpus) {
    std::mt19937 random(20261118);
    int accepted = 0;
    for (int i = 0; i < 20000; ++i) {
        std::string url =
            pick(random, {"https://", "https://", "https://", "HTTPS://", "http://", "https:", "ftp://", "https:///"}) +
            pick(random, {"", "", "", "", "u@", "u:p@", "@"}) +
            pick(random, {"www.roblox.com", "www.roblox.com", "www.roblox.com", "roblox.com", "ROBLOX.com",
                          "evilroblox.com", "roblox.com.example.org", "a..roblox.com", ".roblox.com", "x-y.roblox.com",
                          "[::1]", "", "www.roblox.com."}) +
            pick(random, {"", "", "", "", ":443", ":444", ":", ":0443", ":99999", ":abc", ":000443"});
        const int segments = static_cast<int>(random() % 4);
        for (int s = 0; s < segments; ++s) {
            url += "/";
            url += pick(random, {"", "a", ".", "..", "%2e", "%2E%2e", "%2F", "%5c", "%", "%4", "%41", "\\", "%0a",
                                 "%7f", "%7e", "games"});
        }
        url += pick(random, {"", "?q=%2F..", "?", "#x/../y"});
        if (random() % 10 == 0) url[random() % url.size()] = static_cast<char>(random() % 256);
        const bool expected = reference_valid(url);
        accepted += expected;
        EXPECT_EQ(static_cast<bool>(validate_host_url(url)), expected) << url;
    }
    EXPECT_GT(accepted, 300);
}

TEST(RobloxUrlTest, RedactionNeverEmitsQueryOrFragmentBytes) {
    std::mt19937 random(7);
    const std::string lower = "abcdefghijklmnopqrstuvwxyz0123456789/.-%";
    const std::string upper = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    for (int i = 0; i < 5000; ++i) {
        std::string url =
            pick(random, {"https://", "about:", "wss://", "x:"}) + pick(random, {"www.roblox.com", "h", ""});
        for (int n = static_cast<int>(random() % 30); n > 0; --n) url += lower[random() % lower.size()];
        const std::string secret = [&] {
            std::string s;
            for (int n = 1 + static_cast<int>(random() % 40); n > 0; --n) s += upper[random() % upper.size()];
            return s;
        }();
        url += pick(random, {"?", "#", "?a#"}) + secret;
        const std::string logged = log_url(url) + log_path(url);
        EXPECT_TRUE(std::none_of(logged.begin(), logged.end(), [](char c) { return c >= 'A' && c <= 'Z'; }))
            << url << " -> " << logged;
    }
}

}
}
