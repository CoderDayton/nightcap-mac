// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/client_bundle.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <string>

#include "nightcap/update/payload_integrity.h"
#include "nightcap/update/roblox_provider.h"
#include "update_test_support.h"

namespace nightcap::update {
namespace {

using namespace test_support;

const ExpectedPayloadIdentity kExpected{kCandidateBuild.version_name,
                                        kCandidateBuild.client_version,
                                        {}};

class ClientBundleTest : public ::testing::Test {
 protected:
  PreparedPayload Prepare(const ZipEntries& entries,
                          const ExpectedPayloadIdentity& expected = kExpected) {
    const auto archive = temporary.root() / "client.zip";
    std::filesystem::remove(archive);
    EXPECT_TRUE(WriteZip(archive, entries));
    return PreparePayloadFromArchive(
        archive, expected,
        temporary.root() / ("work-" + std::to_string(++attempts)), "test");
  }

  TemporaryDirectory temporary;
  int attempts = 0;
};

#ifdef NIGHTCAP_MACHO_FIXTURE_DIR
std::string MachOExecutable() {
  return ReadFile(std::filesystem::path(NIGHTCAP_MACHO_FIXTURE_DIR) /
                  "fixture");
}

TEST_F(ClientBundleTest, PreparesAPayloadTheStoreAccepts) {
  const PreparedPayload prepared =
      Prepare(ClientArchiveEntries(kExpected.version_name, MachOExecutable()));
  ASSERT_TRUE(prepared) << prepared.error;
  EXPECT_EQ(prepared.build_id.size(), 32U);
  EXPECT_EQ(prepared.payload_id,
            kExpected.client_version + "-" + prepared.build_id);
  const PayloadIntegrityResult verified =
      VerifyPreparedPayload(prepared.directory);
  ASSERT_TRUE(verified) << verified.error;
  EXPECT_EQ(verified.payload_id, prepared.payload_id);
  EXPECT_EQ(verified.metadata.version_name, kExpected.version_name);
  EXPECT_EQ(verified.metadata.app_file_count, 3U);
}

TEST_F(ClientBundleTest, ACatalogBuildMustHaveTheCatalogUuid) {
  const ZipEntries entries =
      ClientArchiveEntries(kExpected.version_name, MachOExecutable());
  const PreparedPayload any = Prepare(entries);
  ASSERT_TRUE(any) << any.error;

  ExpectedPayloadIdentity exact = kExpected;
  exact.exact_build_id = any.build_id;
  EXPECT_TRUE(Prepare(entries, exact));
  exact.exact_build_id = std::string(32, '0');
  const PreparedPayload other = Prepare(entries, exact);
  EXPECT_FALSE(other);
  EXPECT_EQ(other.error, "downloaded Roblox build is not the catalog's build");
}

TEST_F(ClientBundleTest, RejectsAnotherVersionsBundle) {
  const PreparedPayload prepared =
      Prepare(ClientArchiveEntries("0.1.0.1", MachOExecutable()));
  EXPECT_FALSE(prepared);
  EXPECT_EQ(prepared.error,
            "downloaded Roblox is not version " + kExpected.version_name);
}

TEST_F(ClientBundleTest, RejectsEntriesOutsideTheApp) {
  ZipEntries entries =
      ClientArchiveEntries(kExpected.version_name, MachOExecutable());
  entries.emplace_back("install.sh", "#!/bin/sh\n");
  const PreparedPayload prepared = Prepare(entries);
  EXPECT_FALSE(prepared);
  EXPECT_NE(prepared.error.find("outside RobloxPlayer.app"), std::string::npos);
}
#endif

TEST_F(ClientBundleTest, RejectsAnExecutableThatIsNotMachO) {
  const PreparedPayload prepared =
      Prepare(ClientArchiveEntries(kExpected.version_name, "#!/bin/sh\n"));
  EXPECT_FALSE(prepared);
  EXPECT_NE(prepared.error.find("Roblox executable"), std::string::npos)
      << prepared.error;
}

TEST_F(ClientBundleTest, RejectsABadExpectedIdentity) {
  ExpectedPayloadIdentity expected = kExpected;
  expected.client_version = "../escape";
  EXPECT_FALSE(
      Prepare(ClientArchiveEntries(kExpected.version_name, "x"), expected));
}

// NIGHTCAP_ROBLOX_CLIENT_ZIP=<zip>:<version name> checks a real download.
TEST_F(ClientBundleTest, PreparesARealClientZip) {
  const char* sample = std::getenv("NIGHTCAP_ROBLOX_CLIENT_ZIP");
  if (sample == nullptr) GTEST_SKIP() << "NIGHTCAP_ROBLOX_CLIENT_ZIP is unset";
  const std::string value(sample);
  const std::size_t colon = value.rfind(':');
  ASSERT_NE(colon, std::string::npos);
  ExpectedPayloadIdentity expected = kExpected;
  expected.version_name = value.substr(colon + 1);
  const PreparedPayload prepared = PreparePayloadFromArchive(
      value.substr(0, colon), expected, temporary.root() / "real", "test");
  ASSERT_TRUE(prepared) << prepared.error;
  std::printf("macho_uuid=%s\n", prepared.build_id.c_str());
  const PayloadIntegrityResult verified =
      VerifyPreparedPayload(prepared.directory);
  EXPECT_TRUE(verified) << verified.error;
}

TEST(RobloxProviderTest, ReadsTheClientVersionEndpoint) {
  const ProviderVersion latest = ParseRobloxClientVersion(
      R"({"version":"0.747.0.7471481","clientVersionUpload":"version-8001f8762ae44efe","bootstrapperVersion":"1, 6, 0, 7471481"})");
  ASSERT_TRUE(latest) << latest.error;
  EXPECT_EQ(latest.version_name, "0.747.0.7471481");
  EXPECT_EQ(latest.client_version, "version-8001f8762ae44efe");
  EXPECT_EQ(RobloxClientArchiveUrl(latest.client_version),
            "https://setup.rbxcdn.com/mac/"
            "version-8001f8762ae44efe-RobloxPlayer.zip");

  for (const char* bad :
       {"", "[]", "{}", R"({"version":"0.747.0.7471481"})",
        R"({"version":"0.747/../x","clientVersionUpload":"version-8001f8762ae44efe"})",
        R"({"version":"0.747.0.7471481","clientVersionUpload":"version-8001f8762ae44efe/../x"})",
        R"({"version":7,"clientVersionUpload":"version-8001f8762ae44efe"})"}) {
    const ProviderVersion rejected = ParseRobloxClientVersion(bad);
    EXPECT_FALSE(rejected) << bad;
    EXPECT_FALSE(rejected.error.empty()) << bad;
  }
  EXPECT_TRUE(RobloxClientArchiveUrl("version-../../evil").empty());
}

class RobloxProviderDownloadTest : public ::testing::Test {
 protected:
  RobloxProvider Provider() {
    return RobloxProvider(
        [] { return HttpBytesResult{}; },
        [this](const HttpTransferRequest& request,
               const std::filesystem::path& destination, int) {
          ++downloads;
          url = request.url;
          hosts = request.allowed_hosts;
          if (serve_zip) {
            EXPECT_TRUE(WriteZip(destination, {{"a.txt", "a"}}));
          } else {
            Write(destination, "<html>blocked</html>");
          }
          return HttpDownloadResult{};
        });
  }

  TemporaryDirectory temporary;
  const ProviderVersion version{"0.747.0.7471481", "version-8001f8762ae44efe",
                                {}};
  int downloads = 0;
  bool serve_zip = true;
  std::string url;
  std::vector<std::string> hosts;
};

TEST_F(RobloxProviderDownloadTest, DownloadsOnlyFromRobloxAndReusesTheArchive) {
  const RobloxProvider provider = Provider();
  const auto first = provider.DownloadExact(version, temporary.root());
  ASSERT_TRUE(first) << first.error;
  EXPECT_EQ(first.source, "roblox");
  EXPECT_EQ(url, RobloxClientArchiveUrl(version.client_version));
  EXPECT_EQ(hosts, std::vector<std::string>{"setup.rbxcdn.com"});
  ASSERT_EQ(first.archives.size(), 1U);
  EXPECT_TRUE(std::filesystem::exists(first.archives[0]));

  ASSERT_TRUE(provider.DownloadExact(version, temporary.root()));
  EXPECT_EQ(downloads, 1);
}

TEST_F(RobloxProviderDownloadTest, ReplacesACachedArchiveThatFailsValidation) {
  const RobloxProvider provider = Provider();
  ASSERT_TRUE(provider.DownloadExact(version, temporary.root()));
  int validations = 0;
  const auto repaired = provider.DownloadVerified(
      version, temporary.root(), -1, [&](const ProviderDownloadResult&) {
        return ++validations == 1 ? std::string("stale archive")
                                  : std::string();
      });
  ASSERT_TRUE(repaired) << repaired.error;
  EXPECT_EQ(downloads, 2);

  const auto rejected = provider.DownloadVerified(
      version, temporary.root(), -1,
      [](const ProviderDownloadResult&) { return std::string("bad build"); });
  EXPECT_FALSE(rejected);
  EXPECT_EQ(rejected.error, "bad build");
  EXPECT_TRUE(std::filesystem::is_empty(temporary.root()));
}

TEST_F(RobloxProviderDownloadTest, RejectsAResponseThatIsNotAZip) {
  serve_zip = false;
  const auto result = Provider().DownloadExact(version, temporary.root());
  EXPECT_FALSE(result);
  EXPECT_EQ(result.error, "Roblox response is not a ZIP archive");
  EXPECT_TRUE(std::filesystem::is_empty(temporary.root()));

  const auto invalid = Provider().DownloadExact(
      ProviderVersion{"0.1", "version-nope", {}}, temporary.root());
  EXPECT_FALSE(invalid);
  EXPECT_EQ(invalid.error, "invalid Roblox client version");
}

}  // namespace
}  // namespace nightcap::update
