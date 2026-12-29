// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include "nightcap/update/update_config.h"
#include "update/net/downloader.h"
#include "update/io/elf_build_id.h"
#include "update/roblox/catalog.h"
#include "update/roblox/provider.h"
#include "update/test_support.h"

namespace nightcap::update {
namespace {

using testing::TempDir;
using testing::WriteText;

TEST(UpdateConfig, DefaultsWhenMissing) {
    TempDir dir;
    auto config = LoadUpdateConfig(dir / "config.yaml");
    ASSERT_TRUE(config) << config.error().message;
    EXPECT_TRUE(config->automatic);
    EXPECT_FALSE(config->file_loaded);
}

TEST(UpdateConfig, AutomaticFalse) {
    TempDir dir;
    WriteText(dir / "config.yaml", "version: 1\nupdates:\n  automatic: false\n");
    auto config = LoadUpdateConfig(dir / "config.yaml");
    ASSERT_TRUE(config) << config.error().message;
    EXPECT_FALSE(config->automatic);
    EXPECT_TRUE(config->file_loaded);
    EXPECT_TRUE(config->warnings.empty());
}

TEST(UpdateConfig, SectionWithEveryKeyCommentedOutIsEmpty) {
    TempDir dir;
    WriteText(dir / "config.yaml", "version: 1\nupdates:\n  # automatic: false\n");
    auto config = LoadUpdateConfig(dir / "config.yaml");
    ASSERT_TRUE(config) << config.error().message;
    EXPECT_TRUE(config->automatic);
}

TEST(UpdateConfig, OldFileLoadsWithWarnings) {
    TempDir dir;
    WriteText(dir / "config.yaml",
              "updates:\n  source: apk-pure\n  launch_after_update: true\n  testing_latest_only: true\n"
              "  automatic: true\n");
    auto config = LoadUpdateConfig(dir / "config.yaml");
    ASSERT_TRUE(config) << config.error().message;
    ASSERT_EQ(config->warnings.size(), 1u);
    EXPECT_EQ(config->warnings[0], "updates.testing_latest_only is no longer supported and is ignored");
}

TEST(UpdateConfig, UnknownKeysAndSourcesWarn) {
    TempDir dir;
    WriteText(dir / "config.yaml", "updates:\n  source: mirror\n  colour: blue\n");
    auto config = LoadUpdateConfig(dir / "config.yaml");
    ASSERT_TRUE(config) << config.error().message;
    ASSERT_EQ(config->warnings.size(), 2u);
    EXPECT_EQ(config->warnings[0], "updates.source mirror is not supported; using roblox");
    EXPECT_EQ(config->warnings[1], "unknown updates key: colour");
}

TEST(UpdateConfig, Errors) {
    TempDir dir;
    WriteText(dir / "a.yaml", "updates:\n  automatic: maybe\n");
    auto bad_bool = LoadUpdateConfig(dir / "a.yaml");
    ASSERT_FALSE(bad_bool);
    EXPECT_NE(bad_bool.error().message.find("updates.automatic must be true or false"), std::string::npos);
    WriteText(dir / "b.yaml", "version: 2\n");
    auto bad_version = LoadUpdateConfig(dir / "b.yaml");
    ASSERT_FALSE(bad_version);
    EXPECT_NE(bad_version.error().message.find("only configuration version 1 is supported"), std::string::npos);
    WriteText(dir / "c.yaml", "updates: [1, 2]\n");
    EXPECT_FALSE(LoadUpdateConfig(dir / "c.yaml"));
    WriteText(dir / "d.yaml", "updates:\n  automatic: true\n  automatic: false\n");
    EXPECT_FALSE(LoadUpdateConfig(dir / "d.yaml"));
    WriteText(dir / "e.yaml", "- a\n- b\n");
    EXPECT_FALSE(LoadUpdateConfig(dir / "e.yaml"));
    WriteText(dir / "f.yaml", "updates: {: x\n");
    EXPECT_FALSE(LoadUpdateConfig(dir / "f.yaml"));
    WriteText(dir / "g.yaml", std::string(2 * 1024 * 1024, '#'));
    EXPECT_FALSE(LoadUpdateConfig(dir / "g.yaml"));
}

TEST(Catalog, LoadsListedProfiles) {
    TempDir dir;
    WriteText(dir / "c.json",
              R"({"schema_version":1,"profiles":[
  {"version_name":"0.746.0.7461264","client_version":"version-2fc79d515be6449d","macho_uuid":"FF9B7C5CD0CF326294D4584FF97C39EE","executable_sha256":"C05E82284F5B30EEB8B88D08A5B0EFC093CE0749B700B3B07EA420A1C88AB811","status":"supported","default_allowed":true},
  {"version_name":"0.745.0.1","client_version":"version-aaaaaaaaaaaaaaaa","macho_uuid":"00000000000000000000000000000001","executable_sha256":"1111111111111111111111111111111111111111111111111111111111111111","status":"supported","default_allowed":true},
  {"version_name":"0.999.0.1","client_version":"version-bbbbbbbbbbbbbbbb","macho_uuid":"00000000000000000000000000000002","status":"experimental","default_allowed":true},
  {"version_name":"0.998.0.1","client_version":"version-cccccccccccccccc","macho_uuid":"00000000000000000000000000000003","status":"supported","default_allowed":false},
  "skipped"]})");
    auto catalog = LoadCatalog(dir / "c.json");
    ASSERT_TRUE(catalog) << catalog.error().message;
    EXPECT_EQ(catalog->profiles.size(), 2u);
    EXPECT_EQ(catalog->profiles[0].version_name, "0.746.0.7461264");
    EXPECT_EQ(catalog->profiles[0].macho_uuid, "ff9b7c5cd0cf326294d4584ff97c39ee");
    EXPECT_EQ(catalog->profiles[0].executable_sha256,
              "c05e82284f5b30eeb8b88d08a5b0efc093ce0749b700b3b07ea420a1c88ab811");
    EXPECT_NE(catalog->Find("0.746.0.7461264", "version-2fc79d515be6449d"), nullptr);
    EXPECT_EQ(catalog->Find("0.746.0.7461264", "version-aaaaaaaaaaaaaaaa"), nullptr);
}

TEST(Catalog, Errors) {
    TempDir dir;
    const auto expect_error = [&](const std::string& text) {
        WriteText(dir / "c.json", text);
        EXPECT_FALSE(LoadCatalog(dir / "c.json")) << text;
    };
    expect_error(R"({"schema_version":2,"profiles":[]})");
    expect_error(R"({"schema_version":"1","profiles":[]})");
    expect_error(R"({"schema_version":1,"profiles":{}})");
    expect_error(R"({"schema_version":1,"profiles":[]})");
    expect_error(R"({"schema_version":1,"profiles":[{"status":5,"default_allowed":true}]})");
    expect_error(R"({"schema_version":1,"profiles":[{"status":"supported","default_allowed":"yes"}]})");
    expect_error(R"({"schema_version":1,"profiles":[{"status":"supported","default_allowed":true}]})");
    expect_error(
        R"({"schema_version":1,"profiles":[{"version_name":"","client_version":"version-2fc79d515be6449d","macho_uuid":"ff9b7c5cd0cf326294d4584ff97c39ee","executable_sha256":"1111111111111111111111111111111111111111111111111111111111111111","status":"supported","default_allowed":true}]})");
    expect_error(
        R"({"schema_version":1,"profiles":[{"version_name":"1","client_version":"version-XYZ","macho_uuid":"ff9b7c5cd0cf326294d4584ff97c39ee","executable_sha256":"1111111111111111111111111111111111111111111111111111111111111111","status":"supported","default_allowed":true}]})");
    expect_error(
        R"({"schema_version":1,"profiles":[{"version_name":"1","client_version":"version-2fc79d515be6449d","macho_uuid":"short","executable_sha256":"1111111111111111111111111111111111111111111111111111111111111111","status":"supported","default_allowed":true}]})");
    // A listed build is trusted without a test launch, so its executable hash is required.
    expect_error(
        R"({"schema_version":1,"profiles":[{"version_name":"1","client_version":"version-2fc79d515be6449d","macho_uuid":"ff9b7c5cd0cf326294d4584ff97c39ee","status":"supported","default_allowed":true}]})");
    expect_error(
        R"({"schema_version":1,"profiles":[{"version_name":"1","client_version":"version-2fc79d515be6449d","macho_uuid":"ff9b7c5cd0cf326294d4584ff97c39ee","executable_sha256":"abc","status":"supported","default_allowed":true}]})");
}

TEST(Catalog, VersionOrder) {
    EXPECT_LT(CompareVersionNames("0.746.0.1", "0.747.0.0"), 0);
    EXPECT_GT(CompareVersionNames("0.10", "0.9"), 0);
    EXPECT_EQ(CompareVersionNames("1", "1.0"), 0);
    EXPECT_EQ(CompareVersionNames("1.x", "1.0"), 0);
    EXPECT_GT(CompareVersionNames("1.0.1", "1"), 0);
}

TEST(Catalog, RequiredAfterDefaultsAndLoads) {
    TempDir dir;
    const std::string profile =
        R"({"version_name":"0.749.0.1","client_version":"version-aaaaaaaaaaaaaaaa","macho_uuid":"00000000000000000000000000000001","executable_sha256":"1111111111111111111111111111111111111111111111111111111111111111","status":"supported","default_allowed":true})";
    WriteText(dir / "a.json", R"({"schema_version":1,"profiles":[)" + profile + "]}");
    auto plain = LoadCatalog(dir / "a.json");
    ASSERT_TRUE(plain) << plain.error().message;
    EXPECT_EQ(plain->required_after, kDefaultRequiredAfter);
    WriteText(dir / "b.json", R"({"schema_version":1,"required_after":2,"profiles":[)" + profile + "]}");
    auto set = LoadCatalog(dir / "b.json");
    ASSERT_TRUE(set) << set.error().message;
    EXPECT_EQ(set->required_after, 2);
    for (const char* bad : {"-1", "101", "\"1\"", "1.5"}) {
        WriteText(dir / "c.json",
                  std::string(R"({"schema_version":1,"required_after":)") + bad + R"(,"profiles":[)" + profile + "]}");
        EXPECT_FALSE(LoadCatalog(dir / "c.json")) << bad;
    }
}

TEST(Catalog, AssessRoblox) {
    EXPECT_EQ(AssessRoblox("", "0.749.0.1", 1), RobloxState::kMissing);
    EXPECT_EQ(AssessRoblox("", "", 1), RobloxState::kMissing);
    EXPECT_EQ(AssessRoblox("0.749.0.1", "", 1), RobloxState::kCurrent);
    EXPECT_EQ(AssessRoblox("0.749.0.1", "0.749.0.1", 1), RobloxState::kCurrent);
    EXPECT_EQ(AssessRoblox("0.749.0.2", "0.749.0.1", 1), RobloxState::kAvailable);
    // Roblox took 0.753 back; its servers turn that build away at once.
    EXPECT_EQ(AssessRoblox("0.753.0.1", "0.751.0.1", 1), RobloxState::kRequired);
    EXPECT_EQ(AssessRoblox("0.753.0.1", "0.752.0.1", 5), RobloxState::kRequired);
    EXPECT_EQ(AssessRoblox("1.0.0.1", "0.999.0.1", 5), RobloxState::kRequired);
    EXPECT_EQ(AssessRoblox("0.749.0.1", "0.749.0.2", 1), RobloxState::kAvailable);
    EXPECT_EQ(AssessRoblox("0.748.0.1", "0.749.0.1", 1), RobloxState::kAvailable);
    EXPECT_EQ(AssessRoblox("0.747.0.1", "0.749.0.1", 1), RobloxState::kRequired);
    EXPECT_EQ(AssessRoblox("0.748.0.1", "0.749.0.1", 0), RobloxState::kRequired);
    EXPECT_EQ(AssessRoblox("0.747.0.1", "0.749.0.1", 2), RobloxState::kAvailable);
    EXPECT_EQ(AssessRoblox("0.999.0.1", "1.0.0.1", 5), RobloxState::kRequired);
    EXPECT_EQ(StateName(RobloxState::kRequired), "required");
}

TEST(Catalog, ShippedCatalogLoads) {
#ifdef NIGHTCAP_SHIPPED_CATALOG
    auto catalog = LoadCatalog(NIGHTCAP_SHIPPED_CATALOG);
    ASSERT_TRUE(catalog) << catalog.error().message;
#else
    GTEST_SKIP();
#endif
}

TEST(Downloader, HostAllowlist) {
    const std::vector<std::string> allowed = {"setup.rbxcdn.com"};
    EXPECT_TRUE(HostAllowed("setup.rbxcdn.com", allowed));
    EXPECT_TRUE(HostAllowed("SETUP.rbxcdn.com.", allowed));
    EXPECT_TRUE(HostAllowed("a.setup.rbxcdn.com", allowed));
    EXPECT_FALSE(HostAllowed("evilsetup.rbxcdn.com", allowed));
    EXPECT_FALSE(HostAllowed("rbxcdn.com", allowed));
    EXPECT_TRUE(ValidateDownloadUrl("https://setup.rbxcdn.com/mac/x.zip", allowed));
    EXPECT_FALSE(ValidateDownloadUrl("http://setup.rbxcdn.com/x", allowed));
    EXPECT_FALSE(ValidateDownloadUrl("https://setup.rbxcdn.com:8443/x", allowed));
    EXPECT_FALSE(ValidateDownloadUrl("https://user:pw@setup.rbxcdn.com/x", allowed));
    EXPECT_FALSE(ValidateDownloadUrl("https://example.com/x", allowed));
}

TEST(Discovery, ParsesResponses) {
    auto release = ParseDiscoveryResponse(
        R"({"version":"0.747.0.7471481","clientVersionUpload":"version-0123456789abcdef","x":1})");
    ASSERT_TRUE(release) << release.error().message;
    EXPECT_EQ(release->url, "https://setup.rbxcdn.com/mac/version-0123456789abcdef-RobloxPlayer.zip");
    for (const char* body :
         {"", "[]", R"({"version":"1..2","clientVersionUpload":"version-0123456789abcdef"})",
          R"({"version":".1","clientVersionUpload":"version-0123456789abcdef"})",
          R"({"version":"1.a","clientVersionUpload":"version-0123456789abcdef"})",
          R"({"version":"1.2","clientVersionUpload":"version-XYZ"})",
          R"({"version":5,"clientVersionUpload":"version-0123456789abcdef"})"}) {
        auto bad = ParseDiscoveryResponse(body);
        ASSERT_FALSE(bad) << body;
        EXPECT_EQ(bad.error().message, "Roblox returned no usable client version");
    }
}

TEST(ElfBuildId, ReadsOwnBuildId) {
    auto id = ReadGnuBuildId("/proc/self/exe");
    if (!id) GTEST_SKIP() << id.error().message;
    EXPECT_TRUE(IsLowerHex(*id, 40));
}

TEST(ElfBuildId, RejectsNonElf) {
    TempDir dir;
    WriteText(dir / "x",
              "not an elf at all, but long enough to hold a header ........................................");
    EXPECT_FALSE(ReadGnuBuildId(dir / "x"));
    EXPECT_FALSE(ReadGnuBuildId(dir / "missing"));
}

}  // namespace
}  // namespace nightcap::update
