// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/overlay_config.h"

#include <gtest/gtest.h>
#include <poll.h>

#include <filesystem>

#include "support/scratch.h"

namespace nightcap::session {
namespace {

using test_support::WriteFile;

class OverlayConfigTest : public ::testing::Test {
protected:
    std::filesystem::path File() const { return scratch_.path() / "nightcap/config.yaml"; }
    void Write(std::string_view text) const { WriteFile(File(), text); }

    test_support::ScratchDir scratch_;
};

TEST_F(OverlayConfigTest, ReloadAppliesOnlyTheOverlaySettingsTheFileChanged) {
    Write("version: 1\noverlay:\n  fps: false\n");
    config::OverlaySettings launched;
    launched.ping = true;
    OverlayConfigReloader reloader(File(), launched);
    EXPECT_FALSE(reloader.Reload(launched));

    Write("version: 1\noverlay:\n  fps: true\n");
    std::string error;
    const auto changed = reloader.Reload(launched, &error);
    ASSERT_TRUE(changed) << error;
    EXPECT_TRUE(changed->fps);
    EXPECT_TRUE(changed->ping);

    Write("version: 1\noverlay:\n  fps: maybe\n");
    EXPECT_FALSE(reloader.Reload(*changed, &error));
    EXPECT_NE(error.find("overlay.fps"), std::string::npos) << error;
    EXPECT_FALSE(reloader.Reload(*changed, &error));
    EXPECT_TRUE(error.empty());

    Write("version: 1\noverlay:\n  fps: true\n  location_offset: 40\n  location_flag: true\n  future_widget: on\n");
    const auto offset = reloader.Reload(*changed, &error);
    ASSERT_TRUE(offset) << error;
    EXPECT_EQ(offset->location_offset, 40);
    EXPECT_TRUE(offset->location_flag);
    EXPECT_TRUE(offset->fps);
}

TEST_F(OverlayConfigTest, ReloadFollowsTheUpdateInterval) {
    Write("version: 1\noverlay:\n  fps: true\n");
    config::OverlaySettings launched;
    launched.fps = true;
    OverlayConfigReloader reloader(File(), launched);
    Write("version: 1\noverlay:\n  fps: true\n  update_interval_ms: 250\n");
    std::string error;
    const auto changed = reloader.Reload(launched, &error);
    ASSERT_TRUE(changed) << error;
    EXPECT_EQ(changed->update_interval_ms, 250);
}

TEST_F(OverlayConfigTest, NoticesAChangeWithinTheSameSecond) {
    Write("version: 1\noverlay:\n  fps: false\n");
    OverlayConfigReloader reloader(File(), {});
    Write("version: 1\noverlay:\n  fps: true\n");
    const auto changed = reloader.Reload({});
    ASSERT_TRUE(changed);
    EXPECT_TRUE(changed->fps);
}

TEST_F(OverlayConfigTest, ADeletedFileChangesNothing) {
    Write("version: 1\noverlay:\n  fps: true\n");
    config::OverlaySettings launched;
    launched.fps = true;
    OverlayConfigReloader reloader(File(), launched);
    std::filesystem::remove(File());
    EXPECT_FALSE(reloader.Reload(launched));
    Write("version: 1\noverlay:\n  fps: true\n  ping: true\n");
    const auto back = reloader.Reload(launched);
    ASSERT_TRUE(back);
    EXPECT_TRUE(back->fps);
    EXPECT_TRUE(back->ping);
}

TEST_F(OverlayConfigTest, ReloadWorksWithoutAnErrorOut) {
    Write("version: 1\noverlay:\n  ping: false\n");
    OverlayConfigReloader reloader(File(), {});
    Write("version: 1\noverlay:\n  ping: [\n");
    EXPECT_FALSE(reloader.Reload({}));
}

TEST_F(OverlayConfigTest, WatchSeesWritesAndRenamesOfTheConfigOnly) {
    Write("version: 1\n");
    auto watch = FileWatch::Create(File());
    ASSERT_TRUE(watch) << watch.error().message;
    const auto readable = [&] {
        pollfd entry{(*watch)->fd(), POLLIN, 0};
        return ::poll(&entry, 1, 1000) > 0;
    };
    WriteFile(scratch_.path() / "nightcap/other.yaml", "x: 1\n");
    ASSERT_TRUE(readable());
    EXPECT_FALSE((*watch)->Drain());
    Write("version: 1\noverlay:\n  fps: true\n");
    ASSERT_TRUE(readable());
    EXPECT_TRUE((*watch)->Drain());
    WriteFile(scratch_.path() / "nightcap/config.yaml.tmp", "version: 1\n");
    std::filesystem::rename(scratch_.path() / "nightcap/config.yaml.tmp", File());
    ASSERT_TRUE(readable());
    EXPECT_TRUE((*watch)->Drain());
    EXPECT_FALSE((*watch)->Drain());
}

TEST_F(OverlayConfigTest, DescribesTheSettingsForTheLog) {
    config::OverlaySettings settings;
    settings.fps = true;
    settings.position = config::OverlayPosition::kTopRight;
    EXPECT_EQ(DescribeOverlay(settings),
              "  [server-info] location off, flag off, fps on, ping off, stats at top_right, location offset 12, every "
              "500 ms");
    EXPECT_TRUE(AnyOverlay(settings));
    EXPECT_FALSE(AnyOverlay({}));
}

}
}
