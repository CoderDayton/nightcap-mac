// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/pcm_format.h"

#include <gtest/gtest.h>

namespace nightcap::audio {
namespace {

TEST(AudioPcmFormat, BytesPerSampleAndFrame) {
    EXPECT_EQ(bytes_per_sample(SampleFormat::kU8), 1u);
    EXPECT_EQ(bytes_per_sample(SampleFormat::kS16), 2u);
    EXPECT_EQ(bytes_per_sample(SampleFormat::kS32), 4u);
    EXPECT_EQ(bytes_per_sample(SampleFormat::kF32), 4u);
    EXPECT_EQ(bytes_per_frame({SampleFormat::kS16, 44100, 6}), 12u);
    EXPECT_EQ(bytes_per_frame({SampleFormat::kF32, 48000, 8}), 32u);
    EXPECT_EQ(bytes_per_frame({SampleFormat::kU8, 8000, 1}), 1u);
}

TEST(AudioPcmFormat, AcceptsTheEdgesOfTheRanges) {
    EXPECT_TRUE(validate_format({SampleFormat::kU8, 8000, 1}));
    EXPECT_TRUE(validate_format({SampleFormat::kS32, 384000, 8}));
    EXPECT_TRUE(validate_format({SampleFormat::kF32, 48000, 2}));
}

TEST(AudioPcmFormat, RejectsOutOfRangeValues) {
    for (const PcmFormat bad :
         {PcmFormat{SampleFormat::kF32, 7999, 2}, PcmFormat{SampleFormat::kF32, 384001, 2},
          PcmFormat{SampleFormat::kF32, 48000, 0}, PcmFormat{SampleFormat::kF32, 48000, 9},
          PcmFormat{SampleFormat::kF32, -48000, 2}, PcmFormat{static_cast<SampleFormat>(9), 48000, 2}}) {
        const auto result = validate_format(bad);
        ASSERT_FALSE(result);
        EXPECT_NE(result.error().message.find("invalid"), std::string::npos) << result.error().message;
    }
}

TEST(AudioPcmFormat, RecordingBufferIsOneFrameDuration) {
    auto bytes = recording_buffer_bytes({SampleFormat::kF32, 48000, 2}, 10);
    ASSERT_TRUE(bytes) << bytes.error().message;
    EXPECT_EQ(*bytes, 480u * 8u);
    bytes = recording_buffer_bytes({SampleFormat::kS16, 44100, 1}, 20);
    ASSERT_TRUE(bytes) << bytes.error().message;
    EXPECT_EQ(*bytes, 882u * 2u);
    bytes = recording_buffer_bytes({SampleFormat::kS32, 384000, 8}, 1000);
    ASSERT_TRUE(bytes) << bytes.error().message;
    EXPECT_EQ(*bytes, 384000u * 32u);
}

TEST(AudioPcmFormat, RecordingDurationMustBeWholeFramesInRange) {
    EXPECT_FALSE(recording_buffer_bytes({SampleFormat::kF32, 48000, 2}, 0));
    EXPECT_FALSE(recording_buffer_bytes({SampleFormat::kF32, 48000, 2}, 1001));
    EXPECT_FALSE(recording_buffer_bytes({SampleFormat::kF32, 44100, 2}, 1));
    EXPECT_FALSE(recording_buffer_bytes({SampleFormat::kF32, 11025, 2}, 10));
    EXPECT_TRUE(recording_buffer_bytes({SampleFormat::kF32, 11025, 2}, 40));
    EXPECT_FALSE(recording_buffer_bytes({SampleFormat::kF32, 1000, 2}, 10));
}

}
}
