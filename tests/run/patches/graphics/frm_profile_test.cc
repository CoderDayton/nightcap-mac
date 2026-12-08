// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

const std::vector<unsigned char> kSetup = {
    0x8a, 0x05, 0xeb, 0xd8, 0x41, 0x03, 0x80, 0x3d, 0x2c, 0xd9, 0x41, 0x03, 0x01, 0x75, 0x18, 0x84, 0xc0, 0x74, 0x2b,
    0x0f, 0xb6, 0x05, 0xdf, 0x7d, 0x7a, 0x03, 0xa8, 0x01, 0x74, 0x0f, 0x48, 0x8b, 0x05, 0xdc, 0x7d, 0x7a, 0x03, 0xeb,
    0x08, 0x84, 0xc0, 0x75, 0x09, 0xeb, 0x41, 0xd1, 0xe8, 0x48, 0x85, 0xc0, 0x74, 0x0a, 0x4c, 0x89, 0xe7, 0xe8, 0x8d,
    0x02, 0x00, 0x00, 0xeb, 0x30, 0x48, 0x8d, 0x35, 0x54, 0x08, 0x93, 0x02, 0x48, 0x8d, 0x7d, 0xc0, 0xe8, 0xd3, 0x9c,
    0x8e, 0x01, 0x48, 0x8d, 0x7d, 0xc0, 0x4c, 0x89, 0xe6, 0xba, 0x16, 0x00, 0x00, 0x00, 0xe8, 0x1a, 0xd3, 0xff, 0xff};
const std::vector<unsigned char> kParsePrologue = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55,
                                                   0x41, 0x54, 0x53, 0x48, 0x81, 0xec, 0xb8, 0x00, 0x00, 0x00};

struct FrmImage {
    static constexpr std::size_t kSetupAt = 0x10, kParseAt = 0x200, kTextSize = 0x1400;
    std::vector<unsigned char> bytes;

    explicit FrmImage(std::size_t setups = 1, bool reports = true) {
        bytes.assign(kTextSize, 0x90);
        std::copy(kParsePrologue.begin(), kParsePrologue.end(), bytes.begin() + kParseAt);
        for (std::size_t i = 0; i < setups; ++i) {
            const std::size_t at = kSetupAt + i * 0x80;
            std::copy(kSetup.begin(), kSetup.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
            Put(at + 8, 0x100);
            Put(at + 22, 0x200);
            Put(at + 91, kParseAt - (at + 95));
        }
        bytes.push_back(0);
        const std::size_t message = bytes.size();
        const std::string text = reports ? "[FLog::FRM] Profile override: expected JSON object" : "[FLog::FRM] other";
        bytes.insert(bytes.end(), text.begin(), text.end());
        bytes.push_back(0);
        const std::size_t lea = kParseAt + 0x40;
        bytes[lea] = 0x48, bytes[lea + 1] = 0x8d, bytes[lea + 2] = 0x35;
        Put(lea + 3, message - (lea + 7));
    }
    void Put(std::size_t at, std::size_t value) {
        const auto word = static_cast<std::uint32_t>(value);
        std::memcpy(&bytes[at], &word, sizeof word);
    }
    unsigned char* at(std::size_t offset) { return bytes.data() + offset; }
    std::span<unsigned char> text() { return {bytes.data(), kTextSize}; }
    std::span<unsigned char> strings() { return {bytes.data() + kTextSize, bytes.size() - kTextSize}; }
};

TEST(LocateFrmProfile, FindsTheParserAndTheSetupBranch) {
    FrmImage image;
    const auto site = locate_frm_profile(image.text(), image.strings());
    ASSERT_TRUE(site);
    EXPECT_EQ(site->parse, image.at(FrmImage::kParseAt));
    EXPECT_EQ(site->moderate_branch, image.at(FrmImage::kSetupAt + 13));
    EXPECT_EQ(site->moderate_flag, image.at(FrmImage::kSetupAt + 13 + 0x100));
    EXPECT_EQ(site->override_string, image.at(FrmImage::kSetupAt + 26 + 0x200));
}

// Roblox 0.750 keeps the client in r13 and the string at rbp-0x48; the offsets the patch uses don't move.
TEST(LocateFrmProfile, FindsTheSetupWithOtherRegistersAndStackSlot) {
    FrmImage image;
    image.bytes[FrmImage::kSetupAt + 54] = 0xef;
    image.bytes[FrmImage::kSetupAt + 72] = 0xb8;
    image.bytes[FrmImage::kSetupAt + 81] = 0xb8;
    image.bytes[FrmImage::kSetupAt + 84] = 0xee;
    const auto site = locate_frm_profile(image.text(), image.strings());
    ASSERT_TRUE(site);
    EXPECT_EQ(site->parse, image.at(FrmImage::kParseAt));
    EXPECT_EQ(site->moderate_branch, image.at(FrmImage::kSetupAt + 13));
}

TEST(LocateFrmProfile, RefusesAParserThatDoesNotReportProfiles) {
    FrmImage image(1, false);
    EXPECT_FALSE(locate_frm_profile(image.text(), image.strings()));
}

TEST(LocateFrmProfile, RefusesAParserWhosePrologueChanged) {
    FrmImage image;
    image.bytes[FrmImage::kParseAt + 5] = 0x55;
    EXPECT_FALSE(locate_frm_profile(image.text(), image.strings()));
}

TEST(LocateFrmProfile, RefusesTwoSetups) {
    FrmImage image(2);
    EXPECT_FALSE(locate_frm_profile(image.text(), image.strings()));
}

TEST(MergeFrmProfile, PutsOurKeysOverTheClientsInPlace) {
    EXPECT_EQ(merge_frm_profile(R"({"Distance":{"1":500},"BloomCutoff":6})",
                                R"({"BloomCutoff":9,"ShadowMapUpdatesMax":{"0-21":1}})"),
              R"({"Distance":{"1":500},"BloomCutoff":9,"ShadowMapUpdatesMax":{"0-21":1}})");
    EXPECT_EQ(merge_frm_profile("", R"({"CullPixelsShadowMapHigh":11.0})"), R"({"CullPixelsShadowMapHigh":11.0})");
    EXPECT_EQ(merge_frm_profile("{}", "[1]"), "");
}

TEST(FrmProfileFromSettings, ReadsTheStringFlagAsAnObject) {
    EXPECT_EQ(
        frm_profile_from_settings(
            R"({"FIntX":1,"FStringFRMLockstepProfileOverride":"{\"ShadowMapCascadeUpdateDivisor\":{\"0-21\":2}}"})"),
        R"({"ShadowMapCascadeUpdateDivisor":{"0-21":2}})");
    EXPECT_FALSE(frm_profile_from_settings(R"({"FIntX":1})"));
    EXPECT_FALSE(frm_profile_from_settings("not json"));
    EXPECT_EQ(frm_profile_from_settings(R"({"FStringFRMLockstepProfileOverride":"[1]"})"), "");
    EXPECT_EQ(frm_profile_from_settings(R"({"FStringFRMLockstepProfileOverride":"{}"})"), "");
    EXPECT_EQ(frm_profile_from_settings(R"({"FStringFRMLockstepProfileOverride":3})"), "");
}

TEST(FrmProfileFor, CullsSmallShadowsByDefault) {
    EXPECT_EQ(frm_profile_for("", true), R"({"CullPixelsShadowMapLow":8.0,"CullPixelsShadowMapHigh":8.0})");
    EXPECT_EQ(frm_profile_for(R"({"FIntX":1})", true),
              R"({"CullPixelsShadowMapLow":8.0,"CullPixelsShadowMapHigh":8.0})");
    EXPECT_EQ(frm_profile_for(R"({"FStringFRMLockstepProfileOverride":"[1]"})", true),
              R"({"CullPixelsShadowMapLow":8.0,"CullPixelsShadowMapHigh":8.0})");
}

TEST(FrmProfileFor, PutsTheFlagsKeysOverOurs) {
    EXPECT_EQ(
        frm_profile_for(
            R"({"FStringFRMLockstepProfileOverride":"{\"CullPixelsShadowMapHigh\":2.0,\"LegacyShadowHighCutoff\":22}"})",
            true),
        R"({"CullPixelsShadowMapLow":8.0,"CullPixelsShadowMapHigh":2.0,"LegacyShadowHighCutoff":22})");
}

TEST(FrmProfileFor, LeavesOnlyTheFlagWhenTurnedOff) {
    EXPECT_EQ(frm_profile_for("", false), "");
    EXPECT_EQ(frm_profile_for(R"({"FStringFRMLockstepProfileOverride":"{\"ShadowMapUpdatesMax\":2}"})", false),
              R"({"ShadowMapUpdatesMax":2})");
}

}
}
