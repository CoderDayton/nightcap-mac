// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

// The start of the 0.748 client's scale lookup.
const std::vector<unsigned char> kLookup = {0x55, 0x48, 0x89, 0xe5, 0x8b, 0x05, 0x44, 0x8e, 0xb2, 0x02, 0x85, 0xc0,
                                            0x7e, 0x57, 0x8b, 0x4f, 0x1c, 0x0f, 0xaf, 0x4f, 0x18, 0xf3, 0x0f, 0x2a,
                                            0xc1, 0xf3, 0x0f, 0x5e, 0x05, 0x4d, 0x48, 0x79, 0x01, 0xf3, 0x0f, 0x2a,
                                            0xc8, 0xf3, 0x0f, 0x5e, 0xc8, 0xf3, 0x0f, 0x51, 0xc9};

std::vector<unsigned char> Text(std::initializer_list<std::size_t> lookups) {
    std::vector<unsigned char> text(0x400, 0x90);
    for (const std::size_t at : lookups)
        std::copy(kLookup.begin(), kLookup.end(), text.begin() + static_cast<long>(at));
    return text;
}

TEST(LocateRenderScale, FindsTheLookup) {
    std::vector<unsigned char> text = Text({0x120});
    EXPECT_EQ(locate_render_scale(text), text.data() + 0x120);
}

TEST(LocateRenderScale, RefusesTwoLookups) {
    std::vector<unsigned char> text = Text({0x20, 0x200});
    EXPECT_EQ(locate_render_scale(text), nullptr);
}

TEST(LocateRenderScale, RefusesALookupThatNoLongerTakesTheSquareRoot) {
    std::vector<unsigned char> text = Text({0x120});
    text[0x120 + 43] = 0x59;
    EXPECT_EQ(locate_render_scale(text), nullptr);
}

}  // namespace
}  // namespace nightcap::run
