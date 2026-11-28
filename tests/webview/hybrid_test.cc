// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "hybrid.h"

#include <gtest/gtest.h>

#include <string>

#include "nightcap/webview/protocol.h"

namespace nightcap::webview {
namespace {

std::string command(const std::string& feature, const std::string& callback = R"(,"callbackID":"cb-1")") {
  return R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":{"params":{"feature":")" + feature + R"("}})" +
         callback + "}";
}

TEST(HybridTest, ParsesOnlyTypedCaptchaNavigationEvents) {
  EXPECT_EQ(parse_hybrid_event(command("CaptchaShown")), (HybridEvent{HybridFeature::kCaptchaShown, true}));
  EXPECT_EQ(parse_hybrid_event(command("CaptchaSuccess", "")), (HybridEvent{HybridFeature::kCaptchaSuccess, false}));
  EXPECT_EQ(parse_hybrid_event(command("challengeCompleted"))->feature, HybridFeature::kCaptchaSuccess);
  EXPECT_EQ(parse_hybrid_event(command("ChallengeCompleted"))->feature, HybridFeature::kCaptchaSuccess);
  for (const std::string& bad : {command("Other"), command("CaptchaShown", R"(,"callbackID":7)"),
                                 command("CaptchaShown", R"(,"callbackID":")" + std::string(1025, 'c') + "\""),
                                 command("Captcha\\nShown"), std::string("not json"), std::string("[]"),
                                 std::string(R"({"moduleID":"Other","functionName":"navigateToFeature","params":{"params":{"feature":"CaptchaShown"}}})"),
                                 std::string(R"({"moduleID":"Navigation","functionName":"x","params":{"params":{"feature":"CaptchaShown"}}})"),
                                 std::string(R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":{"params":"CaptchaShown"}})"),
                                 std::string(R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":[]})"),
                                 std::string(R"({"moduleID":")" + std::string(129, 'N') + R"(","functionName":"navigateToFeature"})")}) {
    EXPECT_FALSE(parse_hybrid_event(bad)) << bad;
  }
}

TEST(HybridTest, DescribesCommandsByNameOnly) {
  EXPECT_EQ(describe_hybrid_command(command("TwoStepVerification")),
            "module=Navigation function=navigateToFeature feature=TwoStepVerification");
  EXPECT_EQ(describe_hybrid_command(
                R"({"moduleID":"Challenge","functionName":"complete","params":{"token":"secret-value"}})"),
            "module=Challenge function=complete");
  EXPECT_EQ(describe_hybrid_command(R"({"moduleID":"Bad\nName"})"), "module=? function=?");
  EXPECT_EQ(describe_hybrid_command("not json"), "not a JSON object");
}

TEST(HybridTest, CommandsAreBoundedAndFeaturesNamed) {
  EXPECT_FALSE(is_hybrid_command(""));
  EXPECT_TRUE(is_hybrid_command(std::string(kMaxHybridBytes, 'x')));
  EXPECT_FALSE(is_hybrid_command(std::string(kMaxHybridBytes + 1, 'x')));
  EXPECT_TRUE(is_challenge_solved_feature("CaptchaSuccess"));
  EXPECT_FALSE(is_challenge_solved_feature("CaptchaShown"));
  EXPECT_EQ(feature_name(HybridFeature::kCaptchaShown), "CaptchaShown");
  EXPECT_EQ(feature_name(HybridFeature::kCaptchaSuccess), "CaptchaSuccess");
  EXPECT_EQ(kHybridHandlerName, "RobloxWKHybrid");
}

}
}
