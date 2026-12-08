// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <filesystem>

#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/media.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinVideo : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_corevideo());
        linker_->add_host_library(make_iosurface());
        linker_->add_host_library(make_coremedia());
        linker_->add_host_library(make_videotoolbox());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "video_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("video_probe"), nullptr};
        char* envp[] = {nullptr};
        ASSERT_TRUE(linker_->run_initializers(1, argv, envp));
    }

    void SetUp() override { attach_thread(); }
    int call(const char* name) { return probe<int (*)()>(linker_, name)(); }

    static inline loader::Linker* linker_ = nullptr;

    // The decode probe reads what the encode probe produced, so both run in one test.
    void round_trip(bool hevc) {
        const int encoded = probe<int (*)(int)>(linker_, "_probe_encode")(hevc ? 1 : 0);
        if (encoded == -1) GTEST_SKIP() << "no encoder (libavcodec with " << (hevc ? "libx265" : "libx264") << ")";
        ASSERT_EQ(encoded, 12);
        long worst = 0;
        ASSERT_EQ(probe<int (*)(long*)>(linker_, "_probe_decode")(&worst), 12);
        // 1692 samples per frame: a mean error of two levels allows for lossy coding, not for a wrong picture.
        EXPECT_LT(worst, 1692 * 2);
    }
};

TEST_F(DarwinVideo, TimesConvertAndTheInvalidTimeIsNotANumber) { EXPECT_EQ(call("_probe_time"), 0); }

TEST_F(DarwinVideo, BlockBuffersOwnViewAndBoundTheirMemory) { EXPECT_EQ(call("_probe_block_buffer"), 0); }

TEST_F(DarwinVideo, PixelBuffersLayOutPlanesAndHaveNoSurfaceOrMetalCache) { EXPECT_EQ(call("_probe_pixel_buffer"), 0); }

TEST_F(DarwinVideo, H264EncodesThenDecodesBackToTheSamePicture) { round_trip(false); }

TEST_F(DarwinVideo, HevcEncodesThenDecodesBackToTheSamePicture) { round_trip(true); }

}  // namespace
}  // namespace nightcap::darwin
