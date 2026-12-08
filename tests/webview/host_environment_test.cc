// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "host_environment.h"

#include <gtest/gtest.h>

namespace nightcap::webview {
namespace {

using Changes = std::vector<std::pair<std::string, std::string>>;

const EnvironmentMap kHardware = {{"WEBKIT_DISABLE_COMPOSITING_MODE", "0"}};

TEST(HostEnvironmentTest, DisablesTheSandboxOnlyForTheLinuxulator) {
    for (const char* kernel : {"FreeBSD 14.1-RELEASE", "Linux version 5.15.0 (des@freebsd.org)"}) {
        const HostEnvironment out = decide_host_environment(kernel, kHardware);
        EXPECT_TRUE(out.sandbox_disabled) << kernel;
        EXPECT_EQ(out.changes, (Changes{{"WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS", "1"}}));
    }
    for (std::optional<std::string_view> kernel : std::initializer_list<std::optional<std::string_view>>{
             std::nullopt, "", "Linux version 6.9 (arch)", "Linux version 6.1 (debian)", "NetBSD 10.0", "freebsd"}) {
        EXPECT_FALSE(decide_host_environment(kernel, kHardware).sandbox_disabled);
    }
    for (const char* value : {"0", "1", ""}) {
        EnvironmentMap environment = kHardware;
        environment["WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS"] = value;
        EXPECT_TRUE(decide_host_environment("FreeBSD", environment).changes.empty()) << "explicit " << value;
    }
}

TEST(HostEnvironmentTest, SoftwareCompositingUnlessExplicitlyZero) {
    EXPECT_TRUE(decide_host_environment(std::nullopt, {}).software_compositing);
    EXPECT_FALSE(decide_host_environment(std::nullopt, kHardware).software_compositing);
    for (const char* value : {"1", "", "false"}) {
        EXPECT_TRUE(
            decide_host_environment(std::nullopt, {{"WEBKIT_DISABLE_COMPOSITING_MODE", value}}).software_compositing)
            << value;
    }
    EXPECT_EQ(decide_host_environment(std::nullopt, {}).changes,
              (Changes{{"GSK_RENDERER", "cairo"}, {"GDK_DISABLE", "gl"}}));
    EXPECT_EQ(decide_host_environment(std::nullopt, {{"GSK_RENDERER", ""}, {"GDK_DISABLE", ""}}).changes,
              (Changes{{"GDK_DISABLE", "gl"}}));
    EXPECT_EQ(decide_host_environment(std::nullopt, {{"GSK_RENDERER", "ngl"}, {"GDK_DISABLE", "vulkan"}}).changes,
              (Changes{{"GDK_DISABLE", "vulkan,gl"}}));
    EXPECT_TRUE(
        decide_host_environment(std::nullopt, {{"GSK_RENDERER", "ngl"}, {"GDK_DISABLE", "vulkan,gl"}}).changes.empty());
    EXPECT_EQ(decide_host_environment(std::nullopt, {{"GSK_RENDERER", "ngl"}, {"GDK_DISABLE", "glx"}}).changes,
              (Changes{{"GDK_DISABLE", "glx,gl"}}));
    EXPECT_TRUE(decide_host_environment(std::nullopt, {{"WEBKIT_DISABLE_COMPOSITING_MODE", "0"}, {"GDK_DISABLE", "x"}})
                    .changes.empty());
}

TEST(HostEnvironmentTest, AppIdAndTracing) {
    EXPECT_EQ(decide_host_environment(std::nullopt, kHardware).app_id, kDefaultAppId);
    EXPECT_EQ(decide_host_environment(std::nullopt, {{"FLATPAK_ID", "io.example.App"}}).app_id, "io.example.App");
    EXPECT_EQ(decide_host_environment(std::nullopt, {{"FLATPAK_ID", ""}}).app_id, kDefaultAppId);
    const auto trace = [](EnvironmentMap environment) {
        const HostEnvironment out = decide_host_environment(std::nullopt, environment);
        return std::pair{out.trace, out.trace_bodies};
    };
    EXPECT_EQ(trace({}), std::pair(false, false));
    EXPECT_EQ(trace({{"NIGHTCAP_WEBVIEW_TRACE", "0"}}), std::pair(false, false));
    EXPECT_EQ(trace({{"NIGHTCAP_WEBVIEW_TRACE", ""}}), std::pair(false, false));
    EXPECT_EQ(trace({{"NIGHTCAP_WEBVIEW_TRACE", "1"}}), std::pair(true, false));
    EXPECT_EQ(trace({{"NIGHTCAP_TRACE_ALL", "1"}}), std::pair(true, false));
    EXPECT_EQ(trace({{"NIGHTCAP_TRACE_ALL", "0"}}), std::pair(false, false));
    EXPECT_EQ(trace({{"NIGHTCAP_WEBVIEW_TRACE", "bodies"}}), std::pair(true, true));
    EXPECT_EQ(trace({{"NIGHTCAP_TRACE_ALL", "bodies"}}), std::pair(true, false));
}

}
}
