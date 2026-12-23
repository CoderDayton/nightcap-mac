// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <memory>
#include <utility>
#include <vector>

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinCoreGraphics : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_coregraphics());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "coregraphics_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("coregraphics_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinCoreGraphics, ReportsOneDisplay) { EXPECT_EQ(call("_probe_display"), 31); }
TEST_F(DarwinCoreGraphics, MainDisplayIsOnlineAwakeAndHasARefreshRate) { EXPECT_EQ(call("_probe_display_state"), 63); }

class TwoDisplays : public appkit::HeadlessBackend {
public:
    std::vector<appkit::Display> displays() override {
        return {appkit::Display{0, 0, 3440, 1440, 1, 60, "wide"}, appkit::Display{3440, 0, 1920, 1080, 1, 60, "side"}};
    }
};

// The client takes NSScreen's width over this size as the screen's dpi, which picks its UI layout:
// each display reads as a desktop monitor at 96 dpi.
TEST_F(DarwinCoreGraphics, ScreenSizeIsEachDisplayAtDesktopDpi) {
    std::unique_ptr<appkit::Backend> previous = set_appkit_backend(std::make_unique<TwoDisplays>());
    const auto size = probe<int (*)(unsigned, int)>(linker_, "_probe_screen_size");
    ASSERT_NE(size, nullptr);
    EXPECT_EQ(size(1, 0), 9102);  // 3440 px
    EXPECT_EQ(size(1, 1), 3810);  // 1440 px
    EXPECT_EQ(size(2, 0), 5080);  // 1920 px
    EXPECT_EQ(size(2, 1), 2858);  // 1080 px
    EXPECT_EQ(size(9, 0), 9102) << "an unknown display reads as the main one";
    set_appkit_backend(std::move(previous));
}

TEST_F(DarwinCoreGraphics, EventsCanBeCreatedPostedAndReleased) { EXPECT_EQ(call("_probe_event"), 1); }

TEST_F(DarwinCoreGraphics, PathsKeepTheirElementsAndBounds) { EXPECT_EQ(call("_probe_path"), 7); }
TEST_F(DarwinCoreGraphics, AffineTransformsComposeInCgOrder) { EXPECT_EQ(call("_probe_affine"), 3); }

#if NIGHTCAP_TEST_CG_DRAWS
TEST_F(DarwinCoreGraphics, BitmapContextsDrawFromTheBottomLeft) { EXPECT_EQ(call("_probe_fill_flipped"), 15); }
TEST_F(DarwinCoreGraphics, NonCairoFormatsAreConvertedBothWays) { EXPECT_EQ(call("_probe_fill_converted"), 3); }
TEST_F(DarwinCoreGraphics, ClipsEndWithTheirGraphicsState) { EXPECT_EQ(call("_probe_clip"), 7); }
TEST_F(DarwinCoreGraphics, SourceInLeavesWhatTheShapeDoesNotCover) { EXPECT_EQ(call("_probe_fill_source_in"), 3); }
TEST_F(DarwinCoreGraphics, AStrokeInSourceInLeavesTheRest) { EXPECT_EQ(call("_probe_stroke_source_in"), 3); }
TEST_F(DarwinCoreGraphics, ImagesDrawTopRowUp) { EXPECT_EQ(call("_probe_draw_image"), 3); }
#endif

}  // namespace
}  // namespace nightcap::darwin
