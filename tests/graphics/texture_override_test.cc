// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "texture_override_fixture.h"

namespace nightcap::graphics {
namespace {

namespace fs = std::filesystem;
using testing::Bytes;
using testing::FakeTarget;
using testing::Snapshot;
using testing::Solid;
using testing::TextureOverrideTest;
using texture::HashBytes;

TEST_F(TextureOverrideTest, DisabledWithoutAUsableOverride) {
    EXPECT_FALSE(TextureOverrides(root_ / "missing", {}).enabled());
    EXPECT_FALSE(TextureOverrides(packs_, {}).enabled());
    std::ofstream(packs_ / "notes.txt") << "x";
    std::ofstream(packs_ / "00000000deadbeef_4x4.jpg") << "x";
    ASSERT_TRUE(texture::WritePng(packs_ / "00000000deadbeef.png", Solid(1, 1, 9)));
    ::testing::internal::CaptureStderr();
    const TextureOverrides overrides(packs_, {});
    const std::string log = ::testing::internal::GetCapturedStderr();
    EXPECT_FALSE(overrides.overriding());
    EXPECT_FALSE(overrides.enabled());
    EXPECT_NE(log.find("override skipped: " + (packs_ / "00000000deadbeef.png").string()), std::string::npos);
}

TEST_F(TextureOverrideTest, AnUppercaseExtensionStillCounts) {
    ASSERT_TRUE(texture::WritePng(packs_ / "00000000deadbeef_1x1.PNG", Solid(1, 1, 9)));
    EXPECT_TRUE(TextureOverrides(packs_, {}).overriding());
}

TEST_F(TextureOverrideTest, OnlySizesInThePackGetASessionUnlessDumping) {
    AddOverride(Bytes(64, 1), 4, 4, Solid(4, 4, 7));
    const TextureOverrides overrides(packs_, {});
    EXPECT_TRUE(overrides.overriding());
    EXPECT_FALSE(overrides.dumping());
    EXPECT_NE(overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, std::make_shared<FakeTarget>()), nullptr);
    EXPECT_EQ(overrides.Attach({TexelLayout::kRgba8, 8, 2, 1}, std::make_shared<FakeTarget>()), nullptr);
    const TextureOverrides dumping({}, dumps_);
    EXPECT_TRUE(dumping.dumping());
    EXPECT_NE(dumping.Attach({TexelLayout::kRgba8, 8, 2, 1}, nullptr), nullptr);
}

TEST_F(TextureOverrideTest, MatchShowsTheMipChainOfThePngAtItsOwnSize) {
    const std::vector<std::uint8_t> level = Bytes(4 * 4 * 4, 3);
    AddOverride(level, 4, 4, Solid(8, 8, 200));
    const TextureOverrides overrides(packs_, {});
    auto full = std::make_shared<FakeTarget>();
    auto single = std::make_shared<FakeTarget>();
    auto a = overrides.Attach({TexelLayout::kRgba8, 4, 4, 3}, full);
    auto b = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, single);
    a->LevelZeroUploaded(Snapshot(level, 16));
    b->LevelZeroUploaded(Snapshot(level, 16));
    overrides.WaitIdle();
    ASSERT_EQ(full->shows.size(), 1U);
    const Replacement& shown = full->shows[0];
    EXPECT_EQ(shown.key, (OverrideKey{HashBytes(level.data(), level.size()), 4, 4}));
    ASSERT_EQ(shown.levels.size(), 4U);
    EXPECT_EQ(shown.levels[0].width, 8U);
    EXPECT_EQ(shown.levels[0].pixels, Solid(8, 8, 200).pixels);
    EXPECT_EQ(shown.levels[3].width, 1U);
    ASSERT_EQ(single->shows.size(), 1U);
    EXPECT_EQ(single->shows[0].levels.size(), 1U);
}

TEST_F(TextureOverrideTest, SameBytesAtAnotherSizeDoNotMatch) {
    const std::vector<std::uint8_t> level = Bytes(64, 5);
    AddOverride(level, 4, 4, Solid(4, 4, 1));
    AddOverride(Bytes(64, 6), 8, 2, Solid(8, 2, 1));
    const TextureOverrides overrides(packs_, {});
    auto target = std::make_shared<FakeTarget>();
    auto session = overrides.Attach({TexelLayout::kRgba8, 8, 2, 1}, target);
    ASSERT_NE(session, nullptr);
    session->LevelZeroUploaded(Snapshot(level, 32));
    overrides.WaitIdle();
    EXPECT_EQ(target->shows.size(), 0U);
}

TEST_F(TextureOverrideTest, CatalogNeverMatchesADifferentSize) {
    std::mt19937 random(11);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shapes{{4, 4}, {2, 8}, {8, 2}, {1, 16}, {16, 1}};
    for (int round = 0; round < 10; ++round) {
        fs::remove_all(packs_);
        fs::create_directories(packs_);
        const auto [w1, h1] = shapes[random() % shapes.size()];
        auto [w2, h2] = shapes[random() % shapes.size()];
        if (w1 == w2) std::swap(w2, h2);
        if (w1 == w2) continue;
        const std::vector<std::uint8_t> level = Bytes(64, static_cast<std::uint8_t>(random()));
        AddOverride(level, w1, h1, Solid(w1, h1, 1));
        AddOverride(Bytes(64, 0xEE), w2, h2, Solid(w2, h2, 1));
        const TextureOverrides overrides(packs_, {});
        auto target = std::make_shared<FakeTarget>();
        auto session = overrides.Attach({TexelLayout::kRgba8, w2, h2, 1}, target);
        ASSERT_NE(session, nullptr);
        session->LevelZeroUploaded(Snapshot(level, std::size_t{w2} * 4));
        overrides.WaitIdle();
        EXPECT_EQ(target->shows.size(), 0U) << w1 << "x" << h1 << " vs " << w2 << "x" << h2;
    }
}

TEST_F(TextureOverrideTest, ReuploadKeepsAMatchAndOtherBytesHideIt) {
    const std::vector<std::uint8_t> level = Bytes(64, 9);
    AddOverride(level, 4, 4, Solid(4, 4, 1));
    const TextureOverrides overrides(packs_, {});
    auto target = std::make_shared<FakeTarget>();
    auto session = overrides.Attach({TexelLayout::kRgba8, 4, 4, 1}, target);
    std::vector<std::uint8_t> padded(24 * 4, 0x55);
    for (std::size_t row = 0; row < 4; ++row) std::copy_n(&level[row * 16], 16, &padded[row * 24]);
    session->LevelZeroUploaded(Snapshot(padded, 24));
    session->LevelZeroUploaded(Snapshot(level, 16));
    overrides.WaitIdle();
    EXPECT_EQ(target->shows.size(), 1U);
    EXPECT_EQ(target->hides, 0);
    session->LevelZeroUploaded(Snapshot(Bytes(64, 10), 16));
    overrides.WaitIdle();
    EXPECT_EQ(target->hides, 1);
}

TEST_F(TextureOverrideTest, BlockCompressedTexturesMatchOnTheirBlocks) {
    const std::vector<std::uint8_t> blocks = Bytes(8 * 4, 2);
    AddOverride(blocks, 8, 8, Solid(8, 8, 3));
    const TextureOverrides overrides(packs_, {});
    auto target = std::make_shared<FakeTarget>();
    auto session = overrides.Attach({TexelLayout::kBc1, 8, 8, 1}, target);
    EXPECT_EQ(session->tight_row_bytes(), 16U);
    EXPECT_EQ(session->rows(), 2U);
    session->LevelZeroUploaded(Snapshot(blocks, 16));
    overrides.WaitIdle();
    EXPECT_EQ(target->shows.size(), 1U);
}

}
}
