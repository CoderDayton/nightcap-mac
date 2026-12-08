// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

// The 0.748 client's trace function, up to its request load.
const std::vector<unsigned char> kStart = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,
                                           0x53, 0x48, 0x81, 0xec, 0x08, 0x01, 0x00, 0x00, 0x49, 0x89, 0xce, 0x48,
                                           0x89, 0x95, 0x28, 0xff, 0xff, 0xff, 0x48, 0x89, 0xf3, 0x48, 0x89, 0xbd,
                                           0x18, 0xff, 0xff, 0xff, 0x4c, 0x8b, 0xa6, 0xb0, 0x00, 0x00, 0x00};
constexpr std::string_view kFormat =
    "status:%d %s bodySize:%zu%s%s url:{ %s } ip:%s external:%d numberOfTimesRetried:%d";
constexpr std::size_t kText = 0x1000, kStrings = 0x400;

// One buffer, so the lea's rel32 reaches the strings.
struct Image {
    std::vector<unsigned char> bytes = std::vector<unsigned char>(kText + kStrings, 0x90);
    std::span<unsigned char> text() { return std::span(bytes).first(kText); }
    std::span<unsigned char> strings() { return std::span(bytes).subspan(kText); }

    Image(std::initializer_list<std::size_t> functions, std::size_t lea_after) {
        std::fill(bytes.begin() + kText, bytes.end(), 0);
        std::memcpy(bytes.data() + kText + 0x10, kFormat.data(), kFormat.size());
        bytes[kText + 0x10 + kFormat.size()] = 0;
        for (const std::size_t at : functions) {
            std::copy(kStart.begin(), kStart.end(), bytes.begin() + static_cast<long>(at));
            const std::size_t lea = at + lea_after;
            const unsigned char opcode[] = {0x48, 0x8d, 0x35};
            std::memcpy(bytes.data() + lea, opcode, sizeof opcode);
            const auto offset = static_cast<std::int32_t>(kText + 0x10 - (lea + 7));
            std::memcpy(bytes.data() + lea + 3, &offset, sizeof offset);
        }
    }
};

TEST(LocateHttpTrace, FindsTheFunctionThatLoadsTheStatusFormat) {
    Image image({0x200}, 0x41b);
    EXPECT_EQ(locate_http_trace(image.text(), image.strings()), image.text().data() + 0x200);
}

TEST(LocateHttpTrace, RefusesTwoFunctions) {
    Image image({0x100, 0x900}, 0x41b);
    EXPECT_EQ(locate_http_trace(image.text(), image.strings()), nullptr);
}

TEST(LocateHttpTrace, RefusesALoadTooFarFromAnyStart) {
    Image image({0x10}, 0x900);
    EXPECT_EQ(locate_http_trace(image.text(), image.strings()), nullptr);
}

TEST(HttpFailureLine, ShowsTheHostPathAndBody) {
    EXPECT_EQ(http_failure_line(400, "https://games.roblox.com/v1/games/multiget-playability-status?universeIds=1",
                                R"({"errors":[{"code":0,"message":"BrowserTrackerID is missing or invalid"}]})"),
              "[nightcap] HTTP 400 from games.roblox.com/v1/games/multiget-playability-status: "
              R"({"errors":[{"code":0,"message":"BrowserTrackerID is missing or invalid"}]})");
}

TEST(HttpFailureLine, KeepsItToOneLineOfPrintableText) {
    EXPECT_EQ(http_failure_line(500, "https://a.roblox.com/x", std::string("bad\n\x01gateway\xff", 13)),
              "[nightcap] HTTP 500 from a.roblox.com/x: bad \\x01gateway\\xff");
    const std::string line = *http_failure_line(502, "a/b", std::string(1000, 'z'));
    EXPECT_TRUE(line.ends_with(std::string(300, 'z') + "..."));
}

TEST(HttpFailureLine, WithholdsABodyThatNamesASecret) {
    EXPECT_EQ(http_failure_line(403, "https://auth.roblox.com/v1/x", R"({"authenticationTicket":"abc"})"),
              "[nightcap] HTTP 403 from auth.roblox.com/v1/x: (body withheld: it may hold a sign-in secret)");
    EXPECT_EQ(http_failure_line(403, "a/b", "missing X-CSRF-TOKEN header"),
              "[nightcap] HTTP 403 from a/b: (body withheld: it may hold a sign-in secret)");
    EXPECT_FALSE(http_failure_line(404, "https://a.roblox.com/x", ""));
}

}  // namespace
}  // namespace nightcap::run
