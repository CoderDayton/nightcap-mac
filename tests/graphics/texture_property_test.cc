// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <random>
#include <vector>

#include "bc_decode.h"
#include "resample.h"

namespace nightcap::graphics::texture {
namespace {

using Rgba = std::array<int, 4>;

int Bits(const std::uint8_t* p, int first, int count) {
    int value = 0;
    for (int i = 0; i < count; ++i) value |= ((p[(first + i) / 8] >> ((first + i) % 8)) & 1) << i;
    return value;
}

Rgba Colour565(int c) {
    const int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    return {(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255};
}

Rgba ReferenceColour(const std::uint8_t* p, int texel, bool bc1) {
    const int raw0 = Bits(p, 0, 16), raw1 = Bits(p, 16, 16);
    const Rgba c0 = Colour565(raw0), c1 = Colour565(raw1);
    const int index = Bits(p, 32 + 2 * texel, 2);
    if (index == 0) return c0;
    if (index == 1) return c1;
    Rgba out{0, 0, 0, 255};
    const bool four = !bc1 || raw0 > raw1;
    for (std::size_t ch = 0; ch < 3; ++ch) {
        if (four) {
            out[ch] = index == 2 ? (2 * c0[ch] + c1[ch] + 1) / 3 : (c0[ch] + 2 * c1[ch] + 1) / 3;
        } else {
            out[ch] = index == 2 ? (c0[ch] + c1[ch]) / 2 : 0;
        }
    }
    if (!four && index == 3) out[3] = 0;
    return out;
}

int ReferenceAlpha3(const std::uint8_t* p, int texel) {
    const int a0 = p[0], a1 = p[1];
    const int index = Bits(p + 2, 3 * texel, 3);
    if (index == 0) return a0;
    if (index == 1) return a1;
    if (a0 > a1) return ((8 - index) * a0 + (index - 1) * a1 + 3) / 7;
    if (index == 6) return 0;
    if (index == 7) return 255;
    return ((6 - index) * a0 + (index - 1) * a1 + 2) / 5;
}

Rgba Reference(TexelLayout layout, const std::uint8_t* block, int texel) {
    if (layout == TexelLayout::kBc1) return ReferenceColour(block, texel, true);
    Rgba out = ReferenceColour(block + 8, texel, false);
    out[3] = layout == TexelLayout::kBc2 ? Bits(block, 4 * texel, 4) * 17 : ReferenceAlpha3(block, texel);
    return out;
}

TEST(BcDecodePropertyTest, RandomBlocksMatchTheReference) {
    std::mt19937 random(42);
    for (const TexelLayout layout : {TexelLayout::kBc1, TexelLayout::kBc2, TexelLayout::kBc3}) {
        const std::size_t size = BlockBytes(layout);
        for (int round = 0; round < 4000; ++round) {
            std::vector<std::uint8_t> block(size);
            for (std::uint8_t& byte : block) byte = static_cast<std::uint8_t>(random());
            if (round % 7 == 0 && size == 8) std::swap(block[0], block[2]);
            std::vector<std::uint8_t> out(64);
            ASSERT_TRUE(DecodeBlocks(layout, 4, 4, block.data(), size, out.data()));
            for (int texel = 0; texel < 16; ++texel) {
                const Rgba want = Reference(layout, block.data(), texel);
                for (int ch = 0; ch < 4; ++ch) {
                    ASSERT_EQ(out[static_cast<std::size_t>(texel * 4 + ch)], want[static_cast<std::size_t>(ch)])
                        << "layout " << static_cast<int>(layout) << " round " << round << " texel " << texel << " ch "
                        << ch;
                }
            }
        }
    }
}

RgbaImage RandomImage(std::mt19937& random, std::uint32_t width, std::uint32_t height) {
    RgbaImage image{width, height, std::vector<std::uint8_t>(std::size_t{width} * height * 4)};
    for (std::size_t i = 0; i < image.pixels.size(); ++i) {
        const auto roll = static_cast<unsigned>(random());
        image.pixels[i] = static_cast<std::uint8_t>(i % 4 == 3 && roll % 3 == 0 ? (roll % 2) * 255 : roll >> 8);
    }
    return image;
}

TEST(ResamplePropertyTest, StaysWithinThePremultipliedBoundsOfItsSpan) {
    std::mt19937 random(7);
    for (int round = 0; round < 300; ++round) {
        const auto next = [&] { return static_cast<std::uint32_t>(1 + random() % 17); };
        const std::uint32_t sw = next(), sh = next();
        std::uint32_t dw = next();
        const std::uint32_t dh = next();
        if (dw == sw && dh == sh) ++dw;
        const RgbaImage source = RandomImage(random, sw, sh);
        RgbaImage out;
        ASSERT_TRUE(ResampleRgba(source, dw, dh, out));
        ASSERT_EQ(out.pixels.size(), std::size_t{dw} * dh * 4);
        for (std::uint32_t y = 0; y < dh; ++y) {
            for (std::uint32_t x = 0; x < dw; ++x) {
                const std::uint32_t x0 = x * sw / dw, x1 = std::max(x0 + 1, (x + 1) * sw / dw);
                const std::uint32_t y0 = y * sh / dh, y1 = std::max(y0 + 1, (y + 1) * sh / dh);
                std::array<int, 4> low{255, 255, 255, 255}, high{0, 0, 0, 0};
                for (std::uint32_t sy = y0; sy < y1; ++sy) {
                    for (std::uint32_t sx = x0; sx < x1; ++sx) {
                        const std::uint8_t* p = &source.pixels[(std::size_t{sy} * sw + sx) * 4];
                        low[3] = std::min<int>(low[3], p[3]);
                        high[3] = std::max<int>(high[3], p[3]);
                        if (p[3] == 0) continue;
                        for (std::size_t ch = 0; ch < 3; ++ch) {
                            low[ch] = std::min<int>(low[ch], p[ch]);
                            high[ch] = std::max<int>(high[ch], p[ch]);
                        }
                    }
                }
                const std::uint8_t* o = &out.pixels[(std::size_t{y} * dw + x) * 4];
                ASSERT_GE(o[3], low[3]);
                ASSERT_LE(o[3], high[3]);
                for (std::size_t ch = 0; ch < 3; ++ch) {
                    if (high[3] == 0) {
                        ASSERT_EQ(o[ch], 0);
                    } else {
                        ASSERT_GE(o[ch], low[ch]);
                        ASSERT_LE(o[ch], high[ch]);
                    }
                }
            }
        }
    }
}

TEST(ResampleTest, IdentityIsByteExactAndTransparentColourDoesNotBleed) {
    std::mt19937 random(3);
    const RgbaImage source = RandomImage(random, 9, 5);
    RgbaImage same;
    ASSERT_TRUE(ResampleRgba(source, 9, 5, same));
    EXPECT_EQ(same.pixels, source.pixels);
    const RgbaImage pair{2, 1, {255, 0, 0, 0, 0, 255, 0, 255}};
    RgbaImage one;
    ASSERT_TRUE(ResampleRgba(pair, 1, 1, one));
    EXPECT_EQ(one.pixels, (std::vector<std::uint8_t>{0, 255, 0, 128}));
}

TEST(ResampleTest, RejectsEmptyOrShortInput) {
    RgbaImage out;
    EXPECT_FALSE(ResampleRgba(RgbaImage{}, 1, 1, out));
    EXPECT_FALSE(ResampleRgba(RgbaImage{2, 2, std::vector<std::uint8_t>(15)}, 1, 1, out));
    EXPECT_FALSE(ResampleRgba(RgbaImage{1, 1, std::vector<std::uint8_t>(4)}, 0, 1, out));
}

TEST(MipChainTest, HalvesDownToTheRequestedCount) {
    std::mt19937 random(5);
    EXPECT_EQ(FullMipCount(16, 4), 5U);
    EXPECT_EQ(FullMipCount(1, 1), 1U);
    const std::vector<RgbaImage> chain = BuildMipChain(RandomImage(random, 16, 4), 99);
    ASSERT_EQ(chain.size(), 5U);
    const std::array<std::array<std::uint32_t, 2>, 5> sizes{{{16, 4}, {8, 2}, {4, 1}, {2, 1}, {1, 1}}};
    for (std::size_t i = 0; i < chain.size(); ++i) {
        EXPECT_EQ(chain[i].width, sizes[i][0]);
        EXPECT_EQ(chain[i].height, sizes[i][1]);
    }
    EXPECT_EQ(BuildMipChain(RandomImage(random, 16, 4), 2).size(), 2U);
    EXPECT_EQ(BuildMipChain(RandomImage(random, 16, 4), 0).size(), 1U);
}

}
}
