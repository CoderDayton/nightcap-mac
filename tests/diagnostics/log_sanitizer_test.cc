// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/diagnostics/log_sanitizer.h"

#include <gtest/gtest.h>

#include <random>
#include <string>
#include <vector>

namespace nightcap::diagnostics {
namespace {

TEST(LogSanitizerTest, KeepsDiagnosticLinesAndDropsSecrets) {
    const std::string tail =
        "ial line [vulkan] partial\n"
        "[vulkan] device ready\n"
        "[metal] first Roblox frame presented\n"
        "nightcap: signal 11, fault address 0x0\n"
        "  rip 0x1234  /home/u/lib.dylib+0x10  f\n"
        "[nightcap] cookie .ROBLOSECURITY=secret-token\n"
        "audio: Private Headset connected\n"
        "[window] Authorization: Bearer abc\n"
        "nightcap: fetching https://example.invalid/x\n"
        "[perf] authenticationTicket=ticket\n"
        "[metal] roblox-player:1+gameinfo:abc\n"
        "chatter from private-user\n";
    const std::string kept = SanitizeSupportLog(tail, "/home/u");
    EXPECT_NE(kept.find("[vulkan] device ready\n"), std::string::npos);
    EXPECT_NE(kept.find("first Roblox frame presented"), std::string::npos);
    EXPECT_NE(kept.find("nightcap: signal 11"), std::string::npos);
    EXPECT_NE(kept.find("~/lib.dylib"), std::string::npos);
    EXPECT_NE(kept.find("[vulkan] partial"), std::string::npos);
    for (const char* gone :
         {"secret-token", "Bearer", "example.invalid", "ticket", "gameinfo", "private-user", "/home/u",
          "Private Headset"}) {
        EXPECT_EQ(kept.find(gone), std::string::npos) << gone;
    }
}

TEST(LogSanitizerTest, KeepsVrLines) {
    const std::string kept = SanitizeSupportLog(
        "[vr] playing in the headset through SteamVR/OpenXR\n"
        "[vr] session created, stage space\n",
        "/home/u");
    EXPECT_NE(kept.find("[vr] playing in the headset through SteamVR/OpenXR"), std::string::npos);
    EXPECT_NE(kept.find("[vr] session created, stage space"), std::string::npos);
}

TEST(LogSanitizerTest, LeavesFailedRequestBodiesOutOfBundles) {
    EXPECT_EQ(
        SanitizeSupportLog("[nightcap] HTTP 404 from users.roblox.com/v1/users/12345: {\"errors\":[]}\n", "/home/u"),
        "");
}

TEST(LogSanitizerTest, CutsLongLinesAtACodePoint) {
    std::string line = "[perf] ";
    while (line.size() < 2000) line += "\xc3\xa9";
    const std::string kept = SanitizeSupportLog(line + "\n", "");
    ASSERT_FALSE(kept.empty());
    EXPECT_LE(kept.size(), kMaximumKeptLineBytes + 1);
    EXPECT_NE(static_cast<unsigned char>(kept[kept.size() - 2]), 0xc3);
}

TEST(LogSanitizerTest, HomeIsReplacedOnlyAtAPathBoundary) {
    EXPECT_EQ(RedactHome("/home/u/a /home/user2/b /home/u", "/home/u"), "~/a /home/user2/b ~");
    EXPECT_EQ(RedactHome("/home/u/a", "/home/u/"), "~/a");
    EXPECT_EQ(RedactHome("/x", "/"), "/x");
    EXPECT_EQ(RedactHome("/x", ""), "/x");
}

TEST(LogSanitizerTest, DiagnosticTokens) {
    EXPECT_TRUE(IsDiagnosticToken("version-0.123.4"));
    EXPECT_TRUE(IsDiagnosticToken("a"));
    EXPECT_FALSE(IsDiagnosticToken(""));
    EXPECT_FALSE(IsDiagnosticToken("-leading"));
    EXPECT_FALSE(IsDiagnosticToken("cookie=must-not-be-forwarded"));
    EXPECT_FALSE(IsDiagnosticToken(std::string(65, 'a')));
}

std::string random_secret(std::mt19937& random) {
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-|%";
    std::string secret = "S3cr";
    const std::size_t length = 12 + random() % 40;
    while (secret.size() < length) secret += kAlphabet[random() % (sizeof kAlphabet - 1)];
    return secret;
}

TEST(LogSanitizerTest, NeverEmitsASecretFromTheCorpus) {
    const std::vector<std::string> forms = {
        ".ROBLOSECURITY=_|WARNING:-DO-NOT-SHARE-THIS.--|_{}",
        "Cookie: .ROBLOSECURITY={}",
        "Authorization: Bearer {}",
        "https://www.roblox.com/games/start?ticket={}",
        "http://127.0.0.1:8080/?auth={}",
        "roblox-player:1+launchmode:play+gameinfo:{}+placelauncherurl:x",
        "authenticationTicket={}",
        "openURLs:roblox-player:1+gameinfo:{}"};
    const std::vector<std::string> markers = {
        "[FATAL] ", "[window] ", "[vulkan] ", "nightcap: ", "  rip 0x1 ", "[nightcap] version=1 ", "[perf] ", "[vr] "};
    std::mt19937 random(20261118);
    for (int round = 0; round < 2000; ++round) {
        std::string tail;
        std::vector<std::string> secrets;
        const int lines = 1 + static_cast<int>(random() % 8);
        for (int i = 0; i < lines; ++i) {
            std::string line = markers[random() % markers.size()];
            if (random() % 3 != 0) {
                const std::string secret = random_secret(random);
                std::string form = forms[random() % forms.size()];
                form.replace(form.find("{}"), 2, secret);
                line += form;
                secrets.push_back(secret);
            } else {
                line += "ordinary diagnostic text";
            }
            tail += line;
            if (i + 1 < lines || random() % 2 == 0) tail += '\n';
        }
        const std::string kept = SanitizeSupportLog(tail, "/home/u");
        for (const std::string& secret : secrets) ASSERT_EQ(kept.find(secret), std::string::npos) << tail;
    }
}

}
}
