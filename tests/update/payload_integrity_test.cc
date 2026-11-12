// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/payload_integrity.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <stdlib.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace nightcap::update {
namespace {

constexpr char kClientVersion[] = "version-8001f8762ae44efe";
constexpr char kUuid[] = "0123456789abcdef0123456789abcdef";

class PayloadIntegrityTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/nightcap_payload_XXXXXX";
    ASSERT_NE(mkdtemp(pattern), nullptr);
    root_ = pattern;
    payload_ = root_ / "payload";
    Write(payload_ / kPayloadExecutable, "mach-o bytes");
    Write(payload_ / kPayloadAppDirectory / "Contents/Info.plist", "<plist/>");
    Write(payload_ / kPayloadAppDirectory / "Contents/Resources/content/a.txt", "a");
    WriteMetadata(Metadata());
  }

  void TearDown() override {
    std::error_code error;
    std::filesystem::remove_all(root_, error);
  }

  static void Write(const std::filesystem::path& path, std::string_view contents) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << contents;
  }

  nlohmann::json Metadata() const {
    std::size_t files = 0;
    std::string error;
    const std::string tree = HashAssetTree(payload_ / kPayloadAppDirectory, &files, &error);
    EXPECT_TRUE(error.empty()) << error;
    return {
        {"schema_version", 1},
        {"client", "MacPlayer"},
        {"version_name", "0.747.0.7471481"},
        {"client_version", kClientVersion},
        {"macho_uuid", kUuid},
        {"sha256", {{"executable", HashRegularFile(payload_ / kPayloadExecutable)}}},
        {"app", {{"file_count", files}, {"sha256_tree", tree}}},
    };
  }

  void WriteMetadata(const nlohmann::json& document) const {
    Write(payload_ / kPayloadMetadataFile, document.dump());
  }

  std::filesystem::path root_;
  std::filesystem::path payload_;
};

TEST_F(PayloadIntegrityTest, VerifiesAPreparedMacPayload) {
  const PayloadIntegrityResult verified = VerifyPreparedPayload(payload_, root_ / "digests");
  ASSERT_TRUE(verified) << verified.error;
  EXPECT_EQ(verified.payload_id, std::string(kClientVersion) + "-" + kUuid);
  EXPECT_EQ(verified.metadata.version_name, "0.747.0.7471481");
  EXPECT_EQ(verified.metadata.client_version, kClientVersion);
  EXPECT_EQ(verified.metadata.build_id, kUuid);
  EXPECT_EQ(verified.metadata.app_file_count, 3U);
  // The remembered executable digest gives the same answer.
  EXPECT_TRUE(VerifyPreparedPayload(payload_, root_ / "digests"));
}

TEST_F(PayloadIntegrityTest, RejectsAChangedExecutableOrAppFile) {
  Write(payload_ / kPayloadAppDirectory / "Contents/Resources/content/a.txt", "b");
  EXPECT_TRUE(InspectPreparedPayload(payload_));
  EXPECT_EQ(VerifyPreparedPayload(payload_).error, "payload app tree does not match metadata");

  Write(payload_ / kPayloadExecutable, "other bytes!");
  EXPECT_EQ(VerifyPreparedPayload(payload_).error, std::string("payload hash mismatch: ") + kPayloadExecutable);
}

TEST_F(PayloadIntegrityTest, RejectsAnAddedFile) {
  Write(payload_ / kPayloadAppDirectory / "Contents/MacOS/extra.dylib", "x");
  EXPECT_FALSE(VerifyPreparedPayload(payload_));
}

TEST_F(PayloadIntegrityTest, RejectsAMissingExecutableOrSymlinkedApp) {
  std::filesystem::remove(payload_ / kPayloadExecutable);
  EXPECT_EQ(InspectPreparedPayload(payload_).error, std::string("payload is missing regular file: ") + kPayloadExecutable);

  const std::filesystem::path link = root_ / "link";
  std::filesystem::create_directory_symlink(payload_, link);
  EXPECT_EQ(InspectPreparedPayload(link).error, "payload root is not a real directory");
}

TEST_F(PayloadIntegrityTest, RejectsBadIdentityFields) {
  for (const auto& [field, value] : {std::pair<const char*, const char*>{"client", "WindowsPlayer"},
                                     {"client_version", "version-8001F8762AE44EFE"},
                                     {"client_version", "8001f8762ae44efe"},
                                     {"macho_uuid", "0123"},
                                     {"version_name", ""}}) {
    nlohmann::json document = Metadata();
    document[field] = value;
    WriteMetadata(document);
    EXPECT_EQ(InspectPreparedPayload(payload_).error, "payload metadata identity or hashes are invalid") << field;
  }
  nlohmann::json document = Metadata();
  document["schema_version"] = 2;
  WriteMetadata(document);
  EXPECT_EQ(InspectPreparedPayload(payload_).error, "payload metadata schema is invalid");
  Write(payload_ / kPayloadMetadataFile, "{broken");
  EXPECT_EQ(InspectPreparedPayload(payload_).error, "payload metadata schema is invalid");
}

TEST(ClientVersionTest, AcceptsOnlyRobloxUploadNames) {
  EXPECT_TRUE(IsClientVersion("version-8001f8762ae44efe"));
  EXPECT_FALSE(IsClientVersion("version-8001f8762ae44ef"));
  EXPECT_FALSE(IsClientVersion("version-8001f8762ae44efe/.."));
  EXPECT_FALSE(IsClientVersion(""));
}

}  // namespace
}  // namespace nightcap::update
