// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>

#include "nightcap/darwin/coreaudio.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

// SDL's dummy driver plays and records silence in real time, so callbacks run without sound hardware.
class DarwinCoreAudio : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        ::setenv("SDL_AUDIO_DRIVER", "dummy", 1);
        attach_thread();
        start_audio();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_coreaudio());
        linker_->add_host_library(make_audiotoolbox());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "coreaudio_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("coreaudio_probe"), nullptr};
        char* envp[] = {nullptr};
        ASSERT_TRUE(linker_->run_initializers(1, argv, envp));
    }

    void SetUp() override {
        attach_thread();
        device_ = probe<unsigned (*)()>(linker_, "_probe_default_output")();
        if (device_ == 0) GTEST_SKIP() << "SDL has no audio here";
    }

    static inline loader::Linker* linker_ = nullptr;
    unsigned device_ = 0;
};

TEST_F(DarwinCoreAudio, DefaultOutputAnswersTheClientsDeviceQueries) {
    EXPECT_EQ(probe<int (*)(unsigned)>(linker_, "_probe_device_queries")(device_), 0);
}

TEST_F(DarwinCoreAudio, IoProcRunsAndStopsFromOutside) {
    EXPECT_GE(probe<int (*)(unsigned, int)>(linker_, "_probe_ioproc")(device_, 0), 3);
}

TEST_F(DarwinCoreAudio, IoProcStopsFromInsideItsOwnCallback) {
    EXPECT_EQ(probe<int (*)(unsigned, int)>(linker_, "_probe_ioproc")(device_, 1), 3);
}

TEST_F(DarwinCoreAudio, HalOutputUnitRendersThroughTheCallback) {
    EXPECT_GE(probe<int (*)(unsigned)>(linker_, "_probe_auhal")(device_), 3);
}

TEST_F(DarwinCoreAudio, InputIoProcReceivesCapturedBuffers) {
    const unsigned input = probe<unsigned (*)()>(linker_, "_probe_default_input")();
    if (input == 0) GTEST_SKIP() << "no recording device";
    EXPECT_GE(probe<int (*)(unsigned)>(linker_, "_probe_input_ioproc")(input), 3);
}

TEST_F(DarwinCoreAudio, HalUnitCapturesThroughAudioUnitRender) {
    const unsigned input = probe<unsigned (*)()>(linker_, "_probe_default_input")();
    if (input == 0) GTEST_SKIP() << "no recording device";
    EXPECT_GE(probe<int (*)(unsigned)>(linker_, "_probe_auhal_capture")(input), 3);
}

TEST_F(DarwinCoreAudio, PcmConverterResamplesAndDownmixes) {
    const int frames = probe<int (*)()>(linker_, "_probe_pcm_convert")();
    EXPECT_NEAR(frames, 44100, 64);
}

TEST_F(DarwinCoreAudio, AacEncodesAndDecodesBack) {
    const int result = probe<int (*)()>(linker_, "_probe_aac_roundtrip")();
    if (result == -1) GTEST_SKIP() << "built without libavcodec";
    ASSERT_GT(result, 0);
    EXPECT_EQ(result % 100, 1) << "decoded audio is silent";
    EXPECT_NEAR(result / 100, 48000, 2048);
}

}  // namespace
}  // namespace nightcap::darwin
