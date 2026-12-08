// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "patches/patches.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace nightcap::run {
namespace {

const std::vector<unsigned char> kFlagGetter = {0x55, 0x48, 0x89, 0xe5, 0x8a, 0x05, 0xca, 0xba, 0xec, 0x01, 0x5d, 0xc3};

struct FeatureImage {
    std::vector<unsigned char> bytes;
    std::size_t text_size = 0;
    std::vector<std::size_t> getters;

    explicit FeatureImage(const std::vector<std::string>& names) {
        constexpr std::size_t kSite = 0x20;
        const std::size_t first_getter = names.size() * kSite;
        text_size = first_getter + names.size() * kFlagGetter.size();
        bytes.assign(text_size, 0x90);
        for (std::size_t i = 0; i < names.size(); ++i) {
            getters.push_back(first_getter + i * kFlagGetter.size());
            std::copy(kFlagGetter.begin(), kFlagGetter.end(), bytes.begin() + static_cast<std::ptrdiff_t>(getters[i]));
        }
        for (std::size_t i = 0; i < names.size(); ++i) {
            const std::size_t name = bytes.size();
            bytes.insert(bytes.end(), names[i].begin(), names[i].end());
            bytes.push_back(0);
            const std::size_t site = i * kSite;
            Put(site, {0x48, 0x8d, 0x35}, name - (site + 7));
            Put(site + 7, {0x48, 0x8d, 0x0d}, getters[i] - (site + 14));
            Put(site + 14, {0xba}, names[i].size());
        }
    }
    void Put(std::size_t at, std::vector<unsigned char> opcode, std::size_t value) {
        const auto word = static_cast<std::uint32_t>(value);
        for (unsigned char byte : opcode) bytes[at++] = byte;
        std::memcpy(&bytes[at], &word, sizeof word);
    }
    std::span<unsigned char> text() { return {bytes.data(), text_size}; }
    std::span<unsigned char> strings() { return {bytes.data() + text_size, bytes.size() - text_size}; }
};

TEST(LocateEngineFeature, FindsTheGetterRegisteredForTheName) {
    FeatureImage image({"CustomTitleBarM1Disabled", "CustomTitleBarM1Enabled", "OtherFeature"});
    EXPECT_EQ(locate_engine_feature(image.text(), image.strings(), "CustomTitleBarM1Enabled"),
              image.bytes.data() + image.getters[1]);
}

TEST(LocateEngineFeature, RefusesAGetterThatIsNotAFlagRead) {
    FeatureImage image({"CustomTitleBarM1Enabled"});
    image.bytes[image.getters[0] + 4] = 0x8b;
    EXPECT_EQ(locate_engine_feature(image.text(), image.strings(), "CustomTitleBarM1Enabled"), nullptr);
}

TEST(LocateEngineFeature, RefusesTwoRegistrations) {
    FeatureImage image({"CustomTitleBarM1Enabled", "CustomTitleBarM1Enabled"});
    EXPECT_EQ(locate_engine_feature(image.text(), image.strings(), "CustomTitleBarM1Enabled"), nullptr);
}

TEST(LocateEngineFeature, FindsNothingForAMissingName) {
    FeatureImage image({"OtherFeature"});
    EXPECT_EQ(locate_engine_feature(image.text(), image.strings(), "CustomTitleBarM1Enabled"), nullptr);
}

}
}
