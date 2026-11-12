// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/compatibility_catalog.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace nightcap::update {
namespace {

class CompatibilityCatalogTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/nightcap_catalog_XXXXXX";
    const char* created = mkdtemp(pattern);
    ASSERT_NE(created, nullptr);
    directory = created;
  }

  void TearDown() override {
    std::error_code ignored;
    if (!directory.empty()) std::filesystem::remove_all(directory, ignored);
  }

  nlohmann::json ValidProfile() {
    return {{"status", "supported"},
            {"default_allowed", true},
            {"version_name", "0.747.0.7471481"},
            {"client_version", "version-8001f8762ae44efe"},
            {"macho_uuid", std::string(32, 'A')}};
  }

  CompatibilityCatalogResult Load(const nlohmann::json& document) {
    const auto path = directory / "catalog.json";
    std::ofstream(path) << document.dump();
    return LoadCompatibilityCatalog(path);
  }

  std::filesystem::path directory;
};

TEST_F(CompatibilityCatalogTest, LoadsValidSupportedProfile) {
  const auto catalog =
      Load({{"schema_version", 1}, {"profiles", {ValidProfile()}}});
  ASSERT_TRUE(catalog) << catalog.error;
  ASSERT_EQ(catalog.profiles.size(), 1u);
  EXPECT_EQ(catalog.profiles.front().client_version,
            "version-8001f8762ae44efe");
  EXPECT_EQ(catalog.profiles.front().build_id, std::string(32, 'a'));
}

TEST_F(CompatibilityCatalogTest, RejectsInvalidSchemaTypesWithoutTerminating) {
  for (const auto& version :
       nlohmann::json::array({nullptr, true, "1", 1.0, 4294967297ULL,
                              nlohmann::json::object()})) {
    SCOPED_TRACE(version.dump());
    const auto catalog =
        Load({{"schema_version", version}, {"profiles", {ValidProfile()}}});
    EXPECT_FALSE(catalog);
    EXPECT_FALSE(catalog.error.empty());
  }
}

TEST_F(CompatibilityCatalogTest, RejectsInvalidPolicyTypesWithoutTerminating) {
  const std::pair<const char*, nlohmann::json> invalid[] = {
      {"status", true},
      {"status", 1},
      {"status", nullptr},
      {"default_allowed", "true"},
      {"default_allowed", 1},
      {"default_allowed", nullptr},
      {"client_version", "8001f8762ae44efe"},
      {"client_version", 1},
      {"macho_uuid", std::string(40, 'a')}};
  for (const auto& [name, value] : invalid) {
    SCOPED_TRACE(name);
    SCOPED_TRACE(value.dump());
    auto profile = ValidProfile();
    profile[name] = value;
    const auto catalog = Load({{"schema_version", 1}, {"profiles", {profile}}});
    EXPECT_FALSE(catalog);
    EXPECT_FALSE(catalog.error.empty());
  }
}

TEST_F(CompatibilityCatalogTest, MissingPolicyFieldsCannotAuthorizeAPayload) {
  for (const char* name : {"status", "default_allowed"}) {
    SCOPED_TRACE(name);
    auto profile = ValidProfile();
    profile.erase(name);
    const auto catalog = Load({{"schema_version", 1}, {"profiles", {profile}}});
    EXPECT_FALSE(catalog);
    EXPECT_TRUE(catalog.profiles.empty());
  }
}

TEST_F(CompatibilityCatalogTest, PrefersTheNewestVersionAndFindsByIdentity) {
  auto newer = ValidProfile();
  newer["version_name"] = "0.1000.0.1";
  newer["client_version"] = "version-00000000000000aa";
  const auto catalog =
      Load({{"schema_version", 1}, {"profiles", {newer, ValidProfile()}}});
  ASSERT_TRUE(catalog) << catalog.error;
  ASSERT_EQ(catalog.profiles.size(), 2u);
  // 1000 is newer than 747 by number, not by text.
  EXPECT_EQ(PreferredSupportedProfile(catalog.profiles)->version_name,
            "0.1000.0.1");
  EXPECT_TRUE(FindSupportedProfile(catalog.profiles, "0.747.0.7471481"));
  EXPECT_FALSE(FindSupportedProfile(catalog.profiles, "0.747.0.7471481",
                                    "version-00000000000000aa"));
  EXPECT_FALSE(PreferredSupportedProfile({}));
}

TEST(VersionNameTest, ComparesPartsAsNumbers) {
  EXPECT_LT(CompareVersionNames("0.746.0.7461264", "0.747.0.7471481"), 0);
  EXPECT_GT(CompareVersionNames("0.1000.0.1", "0.999.9.9"), 0);
  EXPECT_EQ(CompareVersionNames("0.747", "0.747.0.0"), 0);
  EXPECT_EQ(CompareVersionNames("", ""), 0);
}

}  // namespace
}  // namespace nightcap::update
