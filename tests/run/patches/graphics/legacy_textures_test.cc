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

const std::vector<unsigned char> kLegacyInsert = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41,
                                                  0x54, 0x53, 0x48, 0x83, 0xec, 0x60, 0x4d, 0x89, 0xc6,
                                                  0x49, 0x89, 0xcf, 0x48, 0x89, 0xfb, 0xc3};

struct LegacyImage {
    std::vector<unsigned char> bytes;
    std::size_t text_size = 0, insert = 0;
    std::vector<std::size_t> sites;

    explicit LegacyImage(const std::vector<std::string>& names, const char* table_name = "LegacyContentTableMx") {
        constexpr std::size_t kCall = 33, kStart = 0x10;
        insert = kStart + names.size() * kCall + 0x10;
        text_size = insert + kLegacyInsert.size();
        bytes.assign(text_size, 0x90);
        std::copy(kLegacyInsert.begin(), kLegacyInsert.end(), bytes.begin() + static_cast<std::ptrdiff_t>(insert));
        bytes.push_back(0);
        const std::size_t anchor_name = bytes.size();
        bytes.insert(bytes.end(), table_name, table_name + std::strlen(table_name));
        bytes.push_back(0);
        const std::size_t id = bytes.size();
        for (char c : std::string("12222317")) bytes.push_back(static_cast<unsigned char>(c));
        bytes.push_back(0);
        Put(0, {0x48, 0x8d, 0x35}, anchor_name - 7);
        for (std::size_t i = 0; i < names.size(); ++i) {
            const std::size_t name = bytes.size();
            bytes.insert(bytes.end(), names[i].begin(), names[i].end());
            bytes.push_back(0);
            const std::size_t site = kStart + i * kCall;
            sites.push_back(site);
            Put(site, {0x48, 0x8d, 0x35}, name - (site + 7));
            Put(site + 7, {0x48, 0x8d, 0x0d}, id - (site + 14));
            Put(site + 14, {0xba}, names[i].size());
            Put(site + 19, {0x41, 0xb8}, 8);
            bytes[site + 25] = 0x48, bytes[site + 26] = 0x89, bytes[site + 27] = 0xdf;
            Put(site + 28, {0xe8}, insert - (site + 33));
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

std::vector<std::string> LegacyNames(std::size_t count) {
    std::vector<std::string> names;
    for (std::size_t i = 0; i < count; ++i) names.push_back("rbxasset://textures/T" + std::to_string(i) + ".png");
    names.push_back("rbxassetid://2229763439");
    return names;
}

TEST(LocateLegacyContentTable, FindsTheInsertAndEveryName) {
    LegacyImage image(LegacyNames(120));
    const auto table = locate_legacy_content_table(image.text(), image.strings());
    ASSERT_TRUE(table);
    EXPECT_EQ(table->insert, image.bytes.data() + image.insert);
    ASSERT_EQ(table->names.size(), 121U);
    EXPECT_EQ(table->names.front(), "rbxasset://textures/T0.png");
    EXPECT_EQ(table->names.back(), "rbxassetid://2229763439");
}

TEST(LocateLegacyContentTable, RefusesTooFewEntries) {
    LegacyImage image(LegacyNames(50));
    EXPECT_FALSE(locate_legacy_content_table(image.text(), image.strings()));
}

TEST(LocateLegacyContentTable, RefusesAnInsertWhosePrologueChanged) {
    LegacyImage image(LegacyNames(120));
    image.bytes[image.insert + 14] = 0x70;
    EXPECT_FALSE(locate_legacy_content_table(image.text(), image.strings()));
}

TEST(LocateLegacyContentTable, RefusesANameThatIsNotAnAssetLiteral) {
    std::vector<std::string> names = LegacyNames(120);
    names[7] = "textures/T7.png";
    LegacyImage image(names);
    EXPECT_FALSE(locate_legacy_content_table(image.text(), image.strings()));
}

TEST(LocateLegacyContentTable, RefusesALengthThatDisagreesWithTheLiteral) {
    LegacyImage image(LegacyNames(120));
    image.Put(image.sites[3] + 14, {0xba}, 5);
    EXPECT_FALSE(locate_legacy_content_table(image.text(), image.strings()));
}

TEST(LocateLegacyContentTable, IgnoresALongerNameEndingInTheTableName) {
    LegacyImage image(LegacyNames(120), "ContentProviderLegacyContentTableMx");
    EXPECT_FALSE(locate_legacy_content_table(image.text(), image.strings()));
}

}
}
