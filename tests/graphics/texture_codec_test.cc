// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <unistd.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "bc_decode.h"
#include "catalog.h"
#include "dds_io.h"
#include "png_io.h"
#include "resample.h"

namespace nightcap::graphics::texture {
namespace {

namespace fs = std::filesystem;

fs::path TempDir(const char* name) {
    fs::path dir = fs::temp_directory_path() / ("nightcap-codec-" + std::to_string(::getpid()) + "-" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

RgbaImage Gradient(std::uint32_t width, std::uint32_t height) {
    RgbaImage image{width, height, std::vector<std::uint8_t>(std::size_t{width} * height * 4)};
    for (std::size_t i = 0; i < image.pixels.size(); ++i) image.pixels[i] = static_cast<std::uint8_t>(i * 7 + 3);
    return image;
}

TEST(TextureHashTest, IsFnv1a64WithSixteenHexDigitNames) {
    EXPECT_EQ(HashBytes(nullptr, 0), 0xcbf29ce484222325ULL);
    const std::uint8_t a = 'a';
    EXPECT_EQ(HashBytes(&a, 1), 0xaf63dc4c8601ec8cULL);
    EXPECT_EQ(HashName(0x1234), "0000000000001234");
    EXPECT_EQ(HashName(0xaf63dc4c8601ec8cULL), "af63dc4c8601ec8c");
}

TEST(TextureHashTest, KnownLevelsKeepTheirHashesAndDumpNames) {
    const std::string foobar = "foobar";
    EXPECT_EQ(HashBytes(reinterpret_cast<const std::uint8_t*>(foobar.data()), foobar.size()), 0x85944171f73967e8ULL);
    std::vector<std::uint8_t> small(64);
    for (std::size_t i = 0; i < small.size(); ++i) small[i] = static_cast<std::uint8_t>(i * 3 + 1);
    EXPECT_EQ(HashBytes(small.data(), small.size()), 0x0cc5483ea4e98ca5ULL);
    EXPECT_EQ(OverrideFileName({HashBytes(small.data(), small.size()), 4, 4}), "0cc5483ea4e98ca5_4x4.png");
    std::vector<std::uint8_t> large(std::size_t{1024} * 1024 * 4);
    for (std::size_t i = 0; i < large.size(); ++i) large[i] = static_cast<std::uint8_t>(i >> 10);
    EXPECT_EQ(HashRows(large.data(), 4096, 4096, 1024), 0x7b304e2e9ac22325ULL);
}

TEST(TextureHashTest, PaddedRowsHashLikeTheTightLevel) {
    const RgbaImage tight = Gradient(3, 5);
    std::vector<std::uint8_t> padded(20 * 5, 0xEE);
    for (std::size_t row = 0; row < 5; ++row) std::memcpy(&padded[row * 20], &tight.pixels[row * 12], 12);
    EXPECT_EQ(HashRows(padded.data(), 20, 12, 5), HashBytes(tight.pixels.data(), tight.pixels.size()));
}

TEST(OverrideNameTest, ParsesHashAndOriginalSize) {
    const auto key = ParseOverrideName("00000000DEADbeef_64x32");
    ASSERT_TRUE(key);
    EXPECT_EQ(key->hash, 0xdeadbeefULL);
    EXPECT_EQ(key->width, 64U);
    EXPECT_EQ(key->height, 32U);
    EXPECT_EQ(OverrideFileName(*key), "00000000deadbeef_64x32.png");
}

TEST(OverrideNameTest, RejectsEverythingElse) {
    for (const char* stem :
         {"00000000deadbeef", "0000000deadbeef_4x4", "00000000deadbeef-4x4", "00000000deadbeeg_4x4",
          "00000000deadbeef_4x4x", "00000000deadbeef_0x4", "00000000deadbeef_4x", "00000000deadbeef_x4",
          "00000000deadbeef_+4x4", "00000000deadbeef_4x4.png", "00000000deadbeef_99999999999x4"}) {
        EXPECT_FALSE(ParseOverrideName(stem)) << stem;
    }
}

TEST(PngTest, RoundTripIsLossless) {
    const fs::path dir = TempDir("roundtrip");
    const RgbaImage image = Gradient(7, 3);
    ASSERT_TRUE(WritePng(dir / "a.png", image));
    const Result<RgbaImage> read = ReadPng(dir / "a.png");
    ASSERT_TRUE(read) << read.error().message;
    EXPECT_EQ(read->width, 7U);
    EXPECT_EQ(read->height, 3U);
    EXPECT_EQ(read->pixels, image.pixels);
    fs::remove_all(dir);
}

TEST(PngTest, MissingFileAndBadImagesFail) {
    const fs::path dir = TempDir("missing");
    EXPECT_FALSE(ReadPng(dir / "none.png"));
    EXPECT_FALSE(WritePng(dir / "empty.png", RgbaImage{}));
    EXPECT_FALSE(WritePng(dir / "short.png", RgbaImage{2, 2, std::vector<std::uint8_t>(15)}));
    fs::remove_all(dir);
}

TEST(PngTest, RejectsImagesOverTheSizeCap) {
    const fs::path dir = TempDir("cap");
    ASSERT_TRUE(
        WritePng(dir / "wide.png", RgbaImage{kMaxPngSide + 1, 1, std::vector<std::uint8_t>((kMaxPngSide + 1) * 4)}));
    const Result<RgbaImage> wide = ReadPng(dir / "wide.png");
    ASSERT_FALSE(wide);
    EXPECT_NE(wide.error().message.find("over the limit"), std::string::npos);
    ASSERT_TRUE(
        WritePng(dir / "big.png", RgbaImage{8192, 2049, std::vector<std::uint8_t>(std::size_t{8192} * 2049 * 4)}));
    EXPECT_FALSE(ReadPng(dir / "big.png"));
    ASSERT_TRUE(WritePng(dir / "edge.png", RgbaImage{kMaxPngSide, 1, std::vector<std::uint8_t>(kMaxPngSide * 4)}));
    EXPECT_TRUE(ReadPng(dir / "edge.png"));
    fs::remove_all(dir);
}

std::array<std::uint8_t, 8> Bc1(std::uint16_t c0, std::uint16_t c1, std::uint32_t indices) {
    return {
        static_cast<std::uint8_t>(c0),
        static_cast<std::uint8_t>(c0 >> 8),
        static_cast<std::uint8_t>(c1),
        static_cast<std::uint8_t>(c1 >> 8),
        static_cast<std::uint8_t>(indices),
        static_cast<std::uint8_t>(indices >> 8),
        static_cast<std::uint8_t>(indices >> 16),
        static_cast<std::uint8_t>(indices >> 24)};
}

std::array<std::uint8_t, 4> At(const std::vector<std::uint8_t>& rgba, std::size_t texel) {
    return {rgba[texel * 4], rgba[texel * 4 + 1], rgba[texel * 4 + 2], rgba[texel * 4 + 3]};
}

using Rgba = std::array<std::uint8_t, 4>;

TEST(BcDecodeTest, Bc1FourAndThreeColourModes) {
    std::vector<std::uint8_t> out(64);
    const auto four = Bc1(0xF800, 0x001F, 0b11'10'01'00);
    ASSERT_TRUE(DecodeBlocks(TexelLayout::kBc1, 4, 4, four.data(), 8, out.data()));
    EXPECT_EQ(At(out, 0), (Rgba{255, 0, 0, 255}));
    EXPECT_EQ(At(out, 1), (Rgba{0, 0, 255, 255}));
    EXPECT_EQ(At(out, 2), (Rgba{170, 0, 85, 255}));
    EXPECT_EQ(At(out, 3), (Rgba{85, 0, 170, 255}));
    const auto three = Bc1(0x001F, 0xF800, 0b11'10'01'00);
    ASSERT_TRUE(DecodeBlocks(TexelLayout::kBc1, 4, 4, three.data(), 8, out.data()));
    EXPECT_EQ(At(out, 2), (Rgba{127, 0, 127, 255}));
    EXPECT_EQ(At(out, 3), (Rgba{0, 0, 0, 0}));
}

TEST(BcDecodeTest, Bc2AndBc3Alpha) {
    std::vector<std::uint8_t> block(16, 0);
    block[0] = 0x0F;
    block[1] = 0xF0;
    std::vector<std::uint8_t> out(64);
    ASSERT_TRUE(DecodeBlocks(TexelLayout::kBc2, 4, 4, block.data(), 16, out.data()));
    EXPECT_EQ(out[3], 255);
    EXPECT_EQ(out[7], 0);
    EXPECT_EQ(out[11], 0);
    EXPECT_EQ(out[15], 255);
    std::vector<std::uint8_t> bc3(16, 0);
    bc3[0] = 200;
    bc3[1] = 60;
    bc3[2] = 0b10'001'000 & 0xFF;
    ASSERT_TRUE(DecodeBlocks(TexelLayout::kBc3, 4, 4, bc3.data(), 16, out.data()));
    EXPECT_EQ(out[3], 200);
    EXPECT_EQ(out[7], 60);
    EXPECT_EQ(out[11], (6 * 200 + 60 + 3) / 7);
    bc3[0] = 60;
    bc3[1] = 200;
    bc3[2] = 0b10'111'110 & 0xFF;
    bc3[3] = 0;
    ASSERT_TRUE(DecodeBlocks(TexelLayout::kBc3, 4, 4, bc3.data(), 16, out.data()));
    EXPECT_EQ(out[3], 0);
    EXPECT_EQ(out[7], 255);
    EXPECT_EQ(out[11], (4 * 60 + 200 + 2) / 5);
}

TEST(BcDecodeTest, ClipsPartialEdgeBlocksAndRejectsBadInput) {
    std::vector<std::uint8_t> blocks(16, 0);
    std::vector<std::uint8_t> out(5 * 3 * 4, 0xAA);
    ASSERT_TRUE(DecodeBlocks(TexelLayout::kBc1, 5, 3, blocks.data(), 16, out.data()));
    EXPECT_EQ(out.size(), 60U);
    EXPECT_FALSE(DecodeBlocks(TexelLayout::kRgba8, 4, 4, blocks.data(), 16, out.data()));
    EXPECT_FALSE(DecodeBlocks(TexelLayout::kBc1, 5, 3, blocks.data(), 15, out.data()));
    EXPECT_FALSE(DecodeBlocks(TexelLayout::kBc1, 4, 4, nullptr, 8, out.data()));
}

TEST(ToRgbaTest, SwapsBgraAndDropsRowPadding) {
    const std::vector<std::uint8_t> bgra{1, 2, 3, 4, 9, 9, 5, 6, 7, 8, 9, 9};
    const auto image = ToRgba(TexelLayout::kBgra8, 1, 2, bgra.data(), 6);
    ASSERT_TRUE(image);
    EXPECT_EQ(image->pixels, (std::vector<std::uint8_t>{3, 2, 1, 4, 7, 6, 5, 8}));
}

void Put32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

std::vector<std::uint8_t> DdsHeader(std::uint32_t width, std::uint32_t height, std::uint32_t flags,
                                    const char* four_cc) {
    std::vector<std::uint8_t> bytes(128);
    std::memcpy(bytes.data(), "DDS ", 4);
    Put32(bytes, 4, 124);
    Put32(bytes, 12, height);
    Put32(bytes, 16, width);
    Put32(bytes, 76, 32);
    Put32(bytes, 80, flags);
    if (four_cc != nullptr) std::memcpy(&bytes[84], four_cc, 4);
    return bytes;
}

void WriteBytes(const fs::path& file, const std::vector<std::uint8_t>& bytes) {
    std::FILE* out = std::fopen(file.c_str(), "wb");
    ASSERT_NE(out, nullptr);
    ASSERT_EQ(std::fwrite(bytes.data(), 1, bytes.size(), out), bytes.size());
    std::fclose(out);
}

TEST(DdsTest, ReadsTheTopLevelOfDxt1AndPlainBgra) {
    const fs::path dir = TempDir("dds");
    std::vector<std::uint8_t> dxt1 = DdsHeader(8, 4, 0x4, "DXT1");
    for (const std::uint16_t colour : {std::uint16_t{0xF800}, std::uint16_t{0x001F}}) {
        const std::array<std::uint8_t, 8> block{
            static_cast<std::uint8_t>(colour), static_cast<std::uint8_t>(colour >> 8), 0, 0, 0, 0, 0, 0};
        dxt1.insert(dxt1.end(), block.begin(), block.end());
    }
    dxt1.insert(dxt1.end(), 8, 0xCC);
    WriteBytes(dir / "sky512_ft.tex", dxt1);
    const Result<RgbaImage> blocks = ReadDds(dir / "sky512_ft.tex");
    ASSERT_TRUE(blocks) << blocks.error().message;
    EXPECT_EQ(blocks->width, 8U);
    EXPECT_EQ(blocks->height, 4U);
    EXPECT_EQ(std::vector<std::uint8_t>(blocks->pixels.begin(), blocks->pixels.begin() + 4),
              (std::vector<std::uint8_t>{255, 0, 0, 255}));
    EXPECT_EQ(std::vector<std::uint8_t>(blocks->pixels.begin() + 16, blocks->pixels.begin() + 20),
              (std::vector<std::uint8_t>{0, 0, 255, 255}));

    std::vector<std::uint8_t> bgra = DdsHeader(2, 1, 0x40, nullptr);
    Put32(bgra, 88, 32);
    Put32(bgra, 92, 0x00FF0000);
    Put32(bgra, 96, 0x0000FF00);
    Put32(bgra, 100, 0x000000FF);
    bgra.insert(bgra.end(), {1, 2, 3, 0, 4, 5, 6, 0});
    WriteBytes(dir / "plain.dds", bgra);
    const Result<RgbaImage> plain = ReadDds(dir / "plain.dds");
    ASSERT_TRUE(plain) << plain.error().message;
    EXPECT_EQ(plain->pixels, (std::vector<std::uint8_t>{3, 2, 1, 255, 6, 5, 4, 255}));
    fs::remove_all(dir);
}

TEST(DdsTest, RefusesShortUnknownAndOversizedFiles) {
    const fs::path dir = TempDir("dds-bad");
    std::vector<std::uint8_t> short_data = DdsHeader(8, 8, 0x4, "DXT1");
    short_data.insert(short_data.end(), 16, 0);
    WriteBytes(dir / "short.dds", short_data);
    EXPECT_FALSE(ReadDds(dir / "short.dds"));
    WriteBytes(dir / "bc7.dds", DdsHeader(4, 4, 0x4, "ATI2"));
    EXPECT_FALSE(ReadDds(dir / "bc7.dds"));
    WriteBytes(dir / "huge.dds", DdsHeader(kMaxDdsSide + 1, 4, 0x4, "DXT1"));
    EXPECT_FALSE(ReadDds(dir / "huge.dds"));
    WriteBytes(dir / "png.dds", {0x89, 'P', 'N', 'G'});
    EXPECT_FALSE(ReadDds(dir / "png.dds"));
    EXPECT_FALSE(ReadDds(dir / "none.dds"));
    fs::remove_all(dir);
}

}
}
