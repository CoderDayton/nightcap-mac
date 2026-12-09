// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <regex>
#include <string>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

TEST(PatchLog, SetsTheConsequenceApartFromTheTiming) {
    testing::internal::CaptureStderr();
    PatchLog("VR").skipped("staying on the desktop");
    const std::string line = testing::internal::GetCapturedStderr();
    EXPECT_TRUE(std::regex_match(
        line,
        std::regex(R"(\[nightcap\] patch 'VR' skipped: client code differs \([0-9.]+ ms\); staying on the desktop\n)")))
        << line;
}

TEST(PatchLog, EndsASkipWithNoConsequenceAtTheTiming) {
    testing::internal::CaptureStderr();
    PatchLog("quic ping").skipped();
    const std::string line = testing::internal::GetCapturedStderr();
    EXPECT_TRUE(std::regex_match(
        line, std::regex(R"(\[nightcap\] patch 'quic ping' skipped: client code differs \([0-9.]+ ms\)\n)")))
        << line;
}

// Found, but not written: the client's code is not to blame.
TEST(PatchLog, TellsAFailedWriteFromASkip) {
    testing::internal::CaptureStderr();
    PatchLog("VR app build").failed("no memory near the function");
    const std::string line = testing::internal::GetCapturedStderr();
    EXPECT_EQ(line, "[nightcap] patch 'VR app build' failed: no memory near the function\n");
}

}  // namespace
}  // namespace nightcap::run
