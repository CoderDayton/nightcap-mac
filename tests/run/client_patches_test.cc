// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "client_patches.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace nightcap::run {
namespace {

const std::int16_t kPattern[] = {0x55, 0x48, kAnyByte, kAnyByte, 0xc3};

// The 0.747 sky-face wrapper, its slot offset 0x260 and call 0.
const std::vector<unsigned char> kSkyWrapper = {
    0x55, 0x48, 0x89, 0xe5, 0x53, 0x50, 0x48, 0x89, 0xfb, 0x89, 0xc8, 0x48, 0xc1, 0xe0, 0x04, 0x48, 0x8d, 0x0c,
    0x06, 0x48, 0x81, 0xc1, 0x60, 0x02, 0x00, 0x00, 0x0f, 0xb6, 0x45, 0x18, 0x50, 0xff, 0x75, 0x10, 0xe8, 0x00,
    0x00, 0x00, 0x00, 0x48, 0x83, 0xc4, 0x10, 0x48, 0x89, 0xd8, 0x48, 0x83, 0xc4, 0x08, 0x5b, 0x5d, 0xc3};

// An image of `callers` sky loads, each a lea of a face name, a call to the
// string's constructor and a call to the wrapper at `wrapper` (or a second
// copy for the last caller when `split`), then the six names.
struct SkyImage {
  std::vector<unsigned char> bytes;
  std::size_t text_size = 0, wrapper = 0;

  SkyImage(std::size_t callers, bool split) {
    const char* faces[] = {"Bk", "Dn", "Ft", "Lf", "Rt", "Up"};
    constexpr std::size_t kSite = 0x30, kSecondCall = 0x28;
    wrapper = callers * kSite + 0x10;
    text_size = wrapper + 2 * kSkyWrapper.size();
    bytes.assign(text_size, 0x90);
    std::copy(kSkyWrapper.begin(), kSkyWrapper.end(), bytes.begin() + static_cast<std::ptrdiff_t>(wrapper));
    std::copy(kSkyWrapper.begin(), kSkyWrapper.end(),
              bytes.begin() + static_cast<std::ptrdiff_t>(wrapper + kSkyWrapper.size()));
    std::vector<std::size_t> names;
    for (const char* face : faces) {
      names.push_back(bytes.size());
      const std::string name = std::string("Sky.Skybox") + face;
      bytes.insert(bytes.end(), name.begin(), name.end());
      bytes.push_back(0);
    }
    for (std::size_t i = 0; i < callers; ++i) {
      const std::size_t site = i * kSite;
      Put(site, {0x48, 0x8d, 0x35}, names[i % names.size()] - (site + 7));
      Put(site + 0x10, {0xe8}, 0x1000);
      const std::size_t target = split && i + 1 == callers ? wrapper + kSkyWrapper.size() : wrapper;
      Put(site + kSecondCall, {0xe8}, target - (site + kSecondCall + 5));
    }
  }
  void Put(std::size_t at, std::vector<unsigned char> opcode, std::size_t displacement) {
    const auto value = static_cast<std::uint32_t>(displacement);
    for (unsigned char byte : opcode) bytes[at++] = byte;
    std::memcpy(&bytes[at], &value, sizeof value);
  }
  std::span<unsigned char> text() { return {bytes.data(), text_size}; }
  std::span<unsigned char> strings() { return {bytes.data() + text_size, bytes.size() - text_size}; }
};

TEST(LocateSkyLoad, FindsTheWrapperTheFaceLoadsCall) {
  SkyImage image(12, false);
  EXPECT_EQ(locate_sky_load(image.text(), image.strings()), image.bytes.data() + image.wrapper);
}

TEST(LocateSkyLoad, RefusesLoadsThatCallTwoFunctions) {
  SkyImage image(12, true);
  EXPECT_EQ(locate_sky_load(image.text(), image.strings()), nullptr);
}

TEST(LocateSkyLoad, RefusesTooFewLoads) {
  SkyImage image(5, false);
  EXPECT_EQ(locate_sky_load(image.text(), image.strings()), nullptr);
}

TEST(LocateSkyLoad, RefusesAWrapperThatChanged) {
  SkyImage image(12, false);
  image.bytes[image.wrapper + 9] = 0x90;
  EXPECT_EQ(locate_sky_load(image.text(), image.strings()), nullptr);
}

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

const std::vector<unsigned char> kLegacyInsert = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x54,
                                                  0x53, 0x48, 0x83, 0xec, 0x60, 0x4d, 0x89, 0xc6, 0x49, 0x89,
                                                  0xcf, 0x48, 0x89, 0xfb, 0xc3};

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

TEST(FindUnique, MatchesThroughBytesThatDiffer) {
  const std::vector<unsigned char> code = {0x90, 0x55, 0x48, 0x12, 0x34, 0xc3, 0x90};
  EXPECT_EQ(find_unique(code, kPattern), 1U);
}

TEST(FindUnique, MatchesAtBothEnds) {
  const std::vector<unsigned char> start = {0x55, 0x48, 0, 0, 0xc3, 0x90};
  EXPECT_EQ(find_unique(start, kPattern), 0U);
  const std::vector<unsigned char> end = {0x90, 0x55, 0x48, 0, 0, 0xc3};
  EXPECT_EQ(find_unique(end, kPattern), 1U);
}

TEST(FindUnique, RefusesTwoMatches) {
  const std::vector<unsigned char> code = {0x55, 0x48, 1, 2, 0xc3, 0x55, 0x48, 3, 4, 0xc3};
  EXPECT_FALSE(find_unique(code, kPattern));
}

TEST(FindUnique, FindsNothingInOtherOrShortCode) {
  const std::vector<unsigned char> other = {0x55, 0x48, 1, 2, 0xc2, 0x55, 0x49, 3, 4, 0xc3};
  EXPECT_FALSE(find_unique(other, kPattern));
  const std::vector<unsigned char> cut = {0x55, 0x48, 1, 2};
  EXPECT_FALSE(find_unique(cut, kPattern));
  EXPECT_FALSE(find_unique({}, kPattern));
  EXPECT_FALSE(find_unique(other, {}));
}

// A first byte that repeats before the match must not hide it.
TEST(FindUnique, FindsAMatchOverlappingAFalseStart) {
  const std::vector<unsigned char> code = {0x55, 0x55, 0x48, 9, 9, 0xc3};
  EXPECT_EQ(find_unique(code, kPattern), 1U);
}

}  // namespace
}  // namespace nightcap::run
