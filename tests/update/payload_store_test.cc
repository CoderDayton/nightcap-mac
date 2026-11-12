// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/payload_store.h"

#include <gtest/gtest.h>
#include <sys/stat.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/update/compatibility_catalog.h"
#include "nightcap/update/payload_integrity.h"
#include "update_test_support.h"

namespace nightcap::update {
namespace {

using namespace test_support;

std::string ActivationManifestFixture(const std::string& payload_id) {
  return nlohmann::json({{"schema_version", 1},
                         {"payload_id", payload_id},
                         {"payload_path", "payloads/" + payload_id}})
             .dump(2) +
         "\n";
}

// Both publication entry points must preserve the original rollback manifest.
class PayloadStorePromotionTest : public ::testing::TestWithParam<bool> {
 protected:
  void SetUp() override {
    root = temporary.root() / "store";
    compatibility = temporary.root() / "compatibility.json";
    prepared = temporary.root() / "prepared";
    WritePreparedPayload(prepared,
                         GetParam() ? kCandidateBuild : kSupportedBuild);
    Write(compatibility, CatalogJson(kSupportedBuild));
    runtime = std::filesystem::canonical("/proc/self/exe");
    PayloadStore store(root, compatibility, runtime);
    const auto staged = store.Stage(prepared);
    ASSERT_TRUE(staged) << staged.error;
    candidate_id = staged.payload_id;
    logs = {temporary.root() / "canary-1.log",
            temporary.root() / "canary-2.log"};
    Write(logs[0], "first independent test launch\n");
    Write(logs[1], "second independent test launch\n");
  }

  PayloadStoreResult Promote(ManifestWriteFault fault = {}) {
    PayloadStore store(root, compatibility, runtime, std::move(fault));
    return GetParam() ? store.PromoteProbation(candidate_id, logs)
                      : store.Promote(candidate_id);
  }

  void ResetManifests(bool previous_present = true) {
    Write(root / "current.json", current_bytes);
    std::filesystem::remove(root / "previous_good.json");
    if (previous_present) Write(root / "previous_good.json", previous_bytes);
  }

  void ExpectManifests(bool previous_present = true) {
    EXPECT_EQ(ReadFile(root / "current.json"), current_bytes);
    EXPECT_EQ(std::filesystem::exists(root / "previous_good.json"),
              previous_present);
    if (previous_present) {
      EXPECT_EQ(ReadFile(root / "previous_good.json"), previous_bytes);
    }
    EXPECT_FALSE(
        std::filesystem::exists(root / ".previous_good-recovery.json"));
    EXPECT_FALSE(
        std::filesystem::exists(root / ".previous_good-recovery.absent"));
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
      EXPECT_NE(entry.path().filename().string().find(".manifest-"), 0U);
    }
  }

  TemporaryDirectory temporary;
  std::filesystem::path root, compatibility, runtime, prepared;
  std::array<std::filesystem::path, 2> logs;
  std::string candidate_id;
  const std::string previous_id = FakePayloadId('b');
  const std::string current_bytes =
      ActivationManifestFixture(FakePayloadId('a'));
  std::string previous_bytes =
      "\n\t" + ActivationManifestFixture(previous_id) + " \n";
  const std::array<ManifestWritePhase, 4> phases = {
      ManifestWritePhase::kCreate, ManifestWritePhase::kWrite,
      ManifestWritePhase::kFileFsync, ManifestWritePhase::kRename};
};

TEST_P(PayloadStorePromotionTest, CurrentWriteFailureRestoresPrevious) {
  for (const auto phase : phases) {
    for (const bool present : {true, false}) {
      SCOPED_TRACE(static_cast<int>(phase));
      SCOPED_TRACE(present);
      ResetManifests(present);
      int faults = 0;
      const auto result = Promote([&](const auto& path, auto at) {
        if (path.filename() != "current.json" || at != phase) return false;
        ++faults;
        return true;
      });
      EXPECT_FALSE(result);
      EXPECT_EQ(faults, 1);
      ExpectManifests(present);
    }
  }
}

TEST_P(PayloadStorePromotionTest, RepeatedApprovalsAcrossSecondsDoNotCollide) {
  if (!GetParam()) GTEST_SKIP();
  const auto started = std::chrono::system_clock::now();
  const auto first_second = std::chrono::duration_cast<std::chrono::seconds>(
      started.time_since_epoch());
  int attempts = 0;
  while (std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch()) <
         first_second + std::chrono::seconds(3)) {
    ResetManifests();
    const auto result = Promote();
    ++attempts;
    ASSERT_EQ(result.error.find("collision"), std::string::npos)
        << "attempt " << attempts << ": " << result.error;
  }
}

TEST_P(PayloadStorePromotionTest, FirstWriteFailurePreservesBothManifests) {
  for (const auto phase : phases) {
    for (const bool present : {true, false}) {
      SCOPED_TRACE(static_cast<int>(phase));
      SCOPED_TRACE(present);
      ResetManifests(present);
      int faults = 0;
      const auto result = Promote([&](const auto& path, auto at) {
        if (path.filename() != "previous_good.json" || at != phase)
          return false;
        ++faults;
        return true;
      });
      EXPECT_FALSE(result);
      EXPECT_EQ(faults, 1);
      ExpectManifests(present);
    }
  }
}

TEST_P(PayloadStorePromotionTest, SuccessfulPublicationKeepsOldCurrent) {
  for (const bool present : {true, false}) {
    ResetManifests(present);
    const auto result = Promote();
    ASSERT_TRUE(result) << result.error;
    EXPECT_EQ(
        nlohmann::json::parse(ReadFile(root / "current.json"))["payload_id"],
        candidate_id);
    EXPECT_EQ(ReadFile(root / "previous_good.json"), current_bytes);
    EXPECT_FALSE(
        std::filesystem::exists(root / ".previous_good-recovery.json"));
    EXPECT_FALSE(
        std::filesystem::exists(root / ".previous_good-recovery.absent"));
  }
}

TEST_P(PayloadStorePromotionTest,
       FailedRestorationRetainsBytesAndBlocksGarbageCollection) {
  for (const auto phase : phases) {
    SCOPED_TRACE(static_cast<int>(phase));
    ResetManifests();
    Write(root / "payloads" / previous_id / "RobloxPlayer", "last fallback");
    Write(root / "quarantine/collision/RobloxPlayer", "quarantined");
    int previous_writes = 0;
    const auto result = Promote([&](const auto& path, auto at) {
      if (path.filename() == "current.json" &&
          at == ManifestWritePhase::kCreate)
        return true;
      return path.filename() == "previous_good.json" && at == phase &&
             ++previous_writes == 2;
    });
    EXPECT_FALSE(result);
    EXPECT_EQ(previous_writes, 2);
    EXPECT_NE(result.error.find("cannot create atomic payload manifest"),
              std::string::npos);
    EXPECT_NE(result.error.find("previous_good restoration failed:"),
              std::string::npos);
    EXPECT_NE(result.error.find("recovery retained at"), std::string::npos);
    EXPECT_EQ(ReadFile(root / "current.json"), current_bytes);
    EXPECT_EQ(ReadFile(root / "previous_good.json"), current_bytes);
    EXPECT_EQ(ReadFile(root / ".previous_good-recovery.json"), previous_bytes);
    PayloadStore store(root, compatibility);
    const auto garbage = store.CollectGarbage({});
    EXPECT_FALSE(garbage);
    EXPECT_TRUE(garbage.removed.empty());
    EXPECT_EQ(garbage.freed_bytes, 0U);
    EXPECT_TRUE(std::filesystem::exists(root / "payloads" / previous_id));
    EXPECT_TRUE(
        std::filesystem::exists(root / "quarantine/collision/RobloxPlayer"));
    EXPECT_FALSE(Promote());
    EXPECT_EQ(ReadFile(root / ".previous_good-recovery.json"), previous_bytes);
    std::filesystem::remove(root / ".previous_good-recovery.json");
  }
}

TEST_P(PayloadStorePromotionTest, FailedAbsenceRestorationRetainsMarker) {
  ResetManifests(false);
  const auto result = Promote([&](const auto& path, auto phase) {
    if (path.filename() != "current.json" ||
        phase != ManifestWritePhase::kCreate)
      return false;
    std::filesystem::remove(root / "previous_good.json");
    Write(root / "previous_good.json/blocked",
          "cannot remove nonempty directory");
    return true;
  });
  EXPECT_FALSE(result);
  EXPECT_NE(result.error.find("cannot create atomic payload manifest"),
            std::string::npos);
  EXPECT_NE(result.error.find("cannot restore absence of previous_good"),
            std::string::npos);
  EXPECT_EQ(ReadFile(root / "current.json"), current_bytes);
  EXPECT_EQ(ReadFile(root / ".previous_good-recovery.absent"), "absent\n");
  PayloadStore store(root, compatibility);
  EXPECT_FALSE(store.CollectGarbage({}));
  EXPECT_TRUE(std::filesystem::exists(root / "payloads" / candidate_id));
  EXPECT_FALSE(Promote());
  EXPECT_EQ(ReadFile(root / ".previous_good-recovery.absent"), "absent\n");
}

TEST_P(PayloadStorePromotionTest, RestoresExplicitlyPresentEmptyPrevious) {
  previous_bytes.clear();
  ResetManifests();
  const auto result = Promote([](const auto& path, auto phase) {
    return path.filename() == "current.json" &&
           phase == ManifestWritePhase::kRename;
  });
  EXPECT_FALSE(result);
  ExpectManifests();
}

TEST_P(PayloadStorePromotionTest, SnapshotFailureDoesNotChangeManifests) {
  for (const auto phase : phases) {
    for (const bool present : {true, false}) {
      SCOPED_TRACE(static_cast<int>(phase));
      SCOPED_TRACE(present);
      ResetManifests(present);
      int faults = 0;
      const auto result = Promote([&](const auto& path, auto at) {
        if (path.filename() != (present ? ".previous_good-recovery.json"
                                        : ".previous_good-recovery.absent") ||
            at != phase)
          return false;
        ++faults;
        return true;
      });
      EXPECT_FALSE(result);
      EXPECT_EQ(faults, 1);
      ExpectManifests(present);
    }
  }
  ResetManifests();
  std::filesystem::remove(root / "previous_good.json");
  std::filesystem::create_directory(root / "previous_good.json");
  EXPECT_FALSE(Promote());
  EXPECT_EQ(ReadFile(root / "current.json"), current_bytes);
  EXPECT_TRUE(std::filesystem::is_directory(root / "previous_good.json"));
  EXPECT_FALSE(std::filesystem::exists(root / ".previous_good-recovery.json"));
}

TEST_P(PayloadStorePromotionTest,
       PendingRecoveryIncludingSymlinksBlocksPublicationAndCollection) {
  ResetManifests();
  Write(root / "payloads" / previous_id / "RobloxPlayer", "last fallback");
  for (const char* name :
       {".previous_good-recovery.json", ".previous_good-recovery.absent"}) {
    for (const bool symlink : {false, true}) {
      SCOPED_TRACE(name);
      SCOPED_TRACE(symlink);
      const auto recovery = root / name;
      if (symlink)
        std::filesystem::create_symlink("missing-target", recovery);
      else
        Write(recovery, "pending recovery bytes");
      const auto result = Promote();
      EXPECT_FALSE(result);
      EXPECT_NE(result.error.find("recovery is pending"), std::string::npos);
      PayloadStore store(root, compatibility);
      EXPECT_FALSE(store.CollectGarbage({}));
      EXPECT_EQ(ReadFile(root / "current.json"), current_bytes);
      EXPECT_EQ(ReadFile(root / "previous_good.json"), previous_bytes);
      EXPECT_TRUE(std::filesystem::exists(root / "payloads" / previous_id));
      if (symlink)
        EXPECT_TRUE(std::filesystem::is_symlink(recovery));
      else
        EXPECT_EQ(ReadFile(recovery), "pending recovery bytes");
      std::filesystem::remove(recovery);
    }
  }
}

TEST_P(PayloadStorePromotionTest,
       NoPreviousExchangeForFirstInstallOrSamePayload) {
  for (const bool same_payload : {false, true}) {
    for (const bool fail_current : {false, true}) {
      for (const bool present : {false, true}) {
        ResetManifests(present);
        if (same_payload)
          Write(root / "current.json", ActivationManifestFixture(candidate_id));
        else
          std::filesystem::remove(root / "current.json");
        const auto before = ReadFile(root / "current.json");
        int other_writes = 0;
        const auto result = Promote([&](const auto& path, auto phase) {
          if (path.filename() != "current.json") ++other_writes;
          return fail_current && path.filename() == "current.json" &&
                 phase == ManifestWritePhase::kCreate;
        });
        EXPECT_EQ(static_cast<bool>(result), !fail_current);
        EXPECT_EQ(other_writes, 0);
        EXPECT_EQ(std::filesystem::exists(root / "previous_good.json"),
                  present);
        if (present) {
          EXPECT_EQ(ReadFile(root / "previous_good.json"), previous_bytes);
        }
        if (fail_current) {
          EXPECT_EQ(ReadFile(root / "current.json"), before);
          EXPECT_EQ(std::filesystem::exists(root / "current.json"),
                    same_payload);
        }
      }
    }
  }
}

TEST_P(PayloadStorePromotionTest,
       CleanupFailureReportsWhetherCurrentWasPublished) {
  for (const bool publish : {false, true}) {
    ResetManifests();
    const auto recovery = root / ".previous_good-recovery.json";
    const auto result = Promote([&](const auto& path, auto phase) {
      if (path.filename() != "current.json" ||
          phase != ManifestWritePhase::kCreate)
        return false;
      // A nonempty directory in the snapshot's place makes its unlink fail.
      const auto bytes = ReadFile(recovery);
      std::filesystem::remove(recovery);
      Write(recovery / "original", bytes);
      return !publish;
    });
    EXPECT_FALSE(result);
    EXPECT_NE(result.error.find("cannot remove previous_good recovery"),
              std::string::npos);
    EXPECT_EQ(
        result.error.find("current manifest published") != std::string::npos,
        publish);
    EXPECT_EQ(ReadFile(recovery / "original"), previous_bytes);
    if (publish) {
      EXPECT_EQ(
          nlohmann::json::parse(ReadFile(root / "current.json"))["payload_id"],
          candidate_id);
      EXPECT_EQ(ReadFile(root / "previous_good.json"), current_bytes);
    } else {
      EXPECT_EQ(ReadFile(root / "current.json"), current_bytes);
      EXPECT_EQ(ReadFile(root / "previous_good.json"), previous_bytes);
    }
    PayloadStore store(root, compatibility);
    EXPECT_FALSE(store.CollectGarbage({}));
    EXPECT_FALSE(Promote());
    std::filesystem::remove_all(recovery);
  }
}

TEST_P(PayloadStorePromotionTest, JsonManifestSchemaTypeReturnsError) {
  Write(root / "current.json", "{\"schema_version\":\"1\"}\n");
  ASSERT_EXIT(
      {
        PayloadStore store(root, compatibility);
        const auto result = store.InspectCurrent();
        std::_Exit(!result && !result.error.empty() ? 0 : 10);
      },
      ::testing::ExitedWithCode(0), "");
}

TEST_P(PayloadStorePromotionTest, JsonIntegrityNestedHashTypeReturnsError) {
  auto metadata =
      nlohmann::json::parse(ReadFile(prepared / kPayloadMetadataFile));
  metadata["sha256"]["executable"] = false;
  Write(prepared / kPayloadMetadataFile, metadata.dump());
  ASSERT_EXIT(
      {
        const auto result = InspectPreparedPayload(prepared);
        std::_Exit(!result && !result.error.empty() ? 0 : 10);
      },
      ::testing::ExitedWithCode(0), "");
}

TEST_P(PayloadStorePromotionTest, JsonCatalogFlagTypeReturnsError) {
  auto catalog = nlohmann::json::parse(ReadFile(compatibility));
  catalog["profiles"][0]["default_allowed"] = "true";
  Write(compatibility, catalog.dump());
  ASSERT_EXIT(
      {
        const auto result = LoadCompatibilityCatalog(compatibility);
        std::_Exit(!result && !result.error.empty() ? 0 : 10);
      },
      ::testing::ExitedWithCode(0), "");
}

std::string JsonWithOverflowNumber(nlohmann::json document,
                                   const nlohmann::json::json_pointer& field) {
  document[field] = "overflow-number";
  std::string contents = document.dump();
  const auto offset = contents.find("\"overflow-number\"");
  contents.replace(offset, std::string("\"overflow-number\"").size(),
                   "18446744073709551616");
  return contents;
}

TEST_P(PayloadStorePromotionTest, JsonManifestRejectsInvalidFields) {
  ASSERT_TRUE(Promote());
  const auto valid = nlohmann::json::parse(ReadFile(root / "current.json"));
  std::vector<std::string> cases = {"null", "[]", "true", "1"};
  for (const char* field :
       {"schema_version", "payload_id", "payload_path", "version_name",
        "client_version", "macho_uuid", "approval_path", "payload_sha256"}) {
    for (const auto& bad :
         nlohmann::json::array({nullptr, true, 42, nlohmann::json::object(),
                                nlohmann::json::array()})) {
      auto document = valid;
      document[field] = bad;
      cases.push_back(document.dump());
    }
    const std::string_view name(field);
    if (name != "approval_path" && name != "payload_sha256") {
      auto document = valid;
      document.erase(field);
      cases.push_back(document.dump());
    }
  }
  for (const auto& bad :
       nlohmann::json::array({"1", 0, -1, 1.0, 4294967297ULL})) {
    auto document = valid;
    document["schema_version"] = bad;
    cases.push_back(document.dump());
  }
  cases.push_back(JsonWithOverflowNumber(
      valid, nlohmann::json::json_pointer("/schema_version")));
  for (const auto& contents : cases) {
    SCOPED_TRACE(contents);
    Write(root / "current.json", contents);
    ASSERT_EXIT(
        {
          PayloadStore store(root, compatibility);
          const auto inspected = store.InspectCurrent();
          const auto verified = store.VerifyCurrent();
          std::_Exit(!inspected && !inspected.error.empty() && !verified &&
                             !verified.error.empty()
                         ? 0
                         : 10);
        },
        ::testing::ExitedWithCode(0), "");
  }
}

TEST_P(PayloadStorePromotionTest, JsonIntegrityRejectsInvalidFields) {
  const auto valid =
      nlohmann::json::parse(ReadFile(prepared / kPayloadMetadataFile));
  std::vector<std::string> cases = {"null", "[]", "true", "1"};
  const std::vector<std::string> fields = {
      "/schema_version", "/client",          "/version_name",
      "/client_version", "/macho_uuid",      "/sha256",
      "/app",            "/sha256/executable", "/app/file_count",
      "/app/sha256_tree"};
  for (const auto& field : fields) {
    const nlohmann::json::json_pointer pointer(field);
    auto missing = valid;
    const auto slash = field.find_last_of('/');
    missing[nlohmann::json::json_pointer(field.substr(0, slash))].erase(
        field.substr(slash + 1));
    cases.push_back(missing.dump());
    for (const auto& bad : nlohmann::json::array(
             {nullptr, true, -1, 1.5, nlohmann::json::array()})) {
      auto document = valid;
      document[pointer] = bad;
      cases.push_back(document.dump());
    }
  }
  for (const char* field : {"/schema_version", "/app/file_count"}) {
    cases.push_back(
        JsonWithOverflowNumber(valid, nlohmann::json::json_pointer(field)));
    auto string_number = valid;
    string_number[nlohmann::json::json_pointer(field)] = "1";
    cases.push_back(string_number.dump());
  }
  for (const char* bad_version :
       {"", "version-", "version-1686400865AE0E40", "1686400865ae0e40"}) {
    auto document = valid;
    document["client_version"] = bad_version;
    cases.push_back(document.dump());
  }
  auto wrapped_schema = valid;
  wrapped_schema["schema_version"] = 4294967297ULL;
  cases.push_back(wrapped_schema.dump());
  for (const auto& contents : cases) {
    SCOPED_TRACE(contents);
    Write(prepared / kPayloadMetadataFile, contents);
    ASSERT_EXIT(
        {
          const auto inspected = InspectPreparedPayload(prepared);
          const auto verified = VerifyPreparedPayload(prepared);
          PayloadStore store(root, compatibility);
          const auto staged = store.Stage(prepared);
          std::_Exit(!inspected && !inspected.error.empty() && !verified &&
                             !verified.error.empty() && !staged &&
                             !staged.error.empty()
                         ? 0
                         : 10);
        },
        ::testing::ExitedWithCode(0), "");
  }
}

TEST_P(PayloadStorePromotionTest, JsonCatalogRejectsInvalidFields) {
  const auto valid = nlohmann::json::parse(ReadFile(compatibility));
  std::vector<std::string> cases = {"null", "[]", "true", "1"};
  for (const char* field : {"schema_version", "profiles"}) {
    auto missing = valid;
    missing.erase(field);
    cases.push_back(missing.dump());
    for (const auto& bad : nlohmann::json::array(
             {nullptr, true, "wrong", 1.5, nlohmann::json::object()})) {
      auto document = valid;
      document[field] = bad;
      cases.push_back(document.dump());
    }
  }
  for (const char* field : {"status", "default_allowed", "version_name",
                            "client_version", "macho_uuid"}) {
    for (const auto& bad :
         nlohmann::json::array({nullptr, 1.5, nlohmann::json::object(),
                                nlohmann::json::array()})) {
      auto document = valid;
      document["profiles"][0][field] = bad;
      cases.push_back(document.dump());
    }
    const std::string_view name(field);
    if (name != "status" && name != "default_allowed") {
      auto missing = valid;
      missing["profiles"][0].erase(field);
      cases.push_back(missing.dump());
    }
  }
  for (const auto& bad : nlohmann::json::array({"true", 1})) {
    auto document = valid;
    document["profiles"][0]["default_allowed"] = bad;
    cases.push_back(document.dump());
  }
  cases.push_back(JsonWithOverflowNumber(
      valid, nlohmann::json::json_pointer("/schema_version")));
  auto wrapped_schema = valid;
  wrapped_schema["schema_version"] = 4294967297ULL;
  cases.push_back(wrapped_schema.dump());
  for (const auto& contents : cases) {
    SCOPED_TRACE(contents);
    Write(compatibility, contents);
    ASSERT_EXIT(
        {
          const auto result = LoadCompatibilityCatalog(compatibility);
          std::_Exit(!result && !result.error.empty() ? 0 : 10);
        },
        ::testing::ExitedWithCode(0), "");
  }
}

TEST_P(PayloadStorePromotionTest,
       JsonOptionalDefaultsAndNumericLimitsStayValid) {
  ASSERT_TRUE(Promote());
  const auto activation =
      nlohmann::json::parse(ReadFile(root / "current.json"));
  PayloadStore store(root, compatibility);
  for (const bool absent : {false, true}) {
    auto document = activation;
    if (absent)
      document.erase("approval_path");
    else
      document["approval_path"] = "";
    document.erase("payload_sha256");
    Write(root / "current.json", document.dump());
    ASSERT_TRUE(store.InspectCurrent());
  }
  Write(root / "current.json", activation.dump());
  ASSERT_TRUE(store.VerifyCurrent());

  auto metadata =
      nlohmann::json::parse(ReadFile(prepared / kPayloadMetadataFile));
  metadata["app"]["file_count"] = 0;
  Write(prepared / kPayloadMetadataFile, metadata.dump());
  auto inspected = InspectPreparedPayload(prepared);
  ASSERT_TRUE(inspected) << inspected.error;
  EXPECT_EQ(inspected.metadata.app_file_count, 0U);
  metadata["app"]["file_count"] = std::numeric_limits<std::size_t>::max();
  Write(prepared / kPayloadMetadataFile, metadata.dump());
  inspected = InspectPreparedPayload(prepared);
  ASSERT_TRUE(inspected) << inspected.error;
  EXPECT_EQ(inspected.metadata.app_file_count,
            std::numeric_limits<std::size_t>::max());

  const auto catalog = nlohmann::json::parse(ReadFile(compatibility));
  for (const char* field : {"status", "default_allowed"}) {
    auto document = catalog;
    auto extra = catalog["profiles"][0];
    extra.erase(field);
    document["profiles"].push_back(extra);
    Write(compatibility, document.dump());
    const auto result = LoadCompatibilityCatalog(compatibility);
    ASSERT_TRUE(result) << result.error;
    EXPECT_EQ(result.profiles.size(), 1U);
  }
  auto document = catalog;
  document["profiles"].push_back(nullptr);
  document["profiles"].push_back(nlohmann::json::array());
  Write(compatibility, document.dump());
  const auto result = LoadCompatibilityCatalog(compatibility);
  ASSERT_TRUE(result) << result.error;
  ASSERT_EQ(result.profiles.size(), 1U);
  EXPECT_EQ(result.profiles[0].client_version, kSupportedBuild.client_version);
}

INSTANTIATE_TEST_SUITE_P(Publication, PayloadStorePromotionTest,
                         ::testing::Values(false, true));

class PayloadStoreTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Write(compatibility, CatalogJson(kSupportedBuild));
  }

  static void MakeWritable(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::permissions(path, std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::add, error);
    ASSERT_FALSE(error);
  }

  TemporaryDirectory temporary;
  const std::filesystem::path prepared = temporary.root() / "prepared";
  const std::filesystem::path store_root = temporary.root() / "store";
  const std::filesystem::path compatibility =
      temporary.root() / "compatibility.json";
};

TEST_F(PayloadStoreTest, CollectsSupersededPayloadsAndKeepsTheRollbackTarget) {
  const std::string active = FakePayloadId('a');
  const std::string rollback = FakePayloadId('b');
  const std::string reference = FakePayloadId('c');
  const std::string superseded = FakePayloadId('d');
  const std::string abandoned = ".stage-" + superseded + "-4242";
  for (const std::string& id :
       {active, rollback, reference, superseded, abandoned}) {
    Write(store_root / "payloads" / id / "RobloxPlayer", "payload bytes");
  }
  // Payloads are published read-only; the collector has to cope.
  ASSERT_EQ(chmod((store_root / "payloads" / superseded).c_str(), 0555), 0);
  Write(store_root / "current.json", ActivationManifestFixture(active));
  Write(store_root / "previous_good.json", ActivationManifestFixture(rollback));

  PayloadStore store(store_root, compatibility);
  const PayloadGarbageResult collected = store.CollectGarbage({reference});
  ASSERT_TRUE(collected) << collected.error;
  EXPECT_EQ(collected.removed.size(), 2U);
  EXPECT_GT(collected.freed_bytes, 0U);
  EXPECT_TRUE(std::filesystem::exists(store_root / "payloads" / active));
  EXPECT_TRUE(std::filesystem::exists(store_root / "payloads" / rollback));
  EXPECT_TRUE(std::filesystem::exists(store_root / "payloads" / reference));
  EXPECT_FALSE(std::filesystem::exists(store_root / "payloads" / superseded));
  EXPECT_FALSE(std::filesystem::exists(store_root / "payloads" / abandoned));
}

// The metadata carries the moment of preparation; restaging the same bytes
// must not quarantine the installed payload and force another download.
TEST_F(PayloadStoreTest, RestagingIdenticalBytesKeepsTheInstalledPayload) {
  const std::filesystem::path restaged = temporary.root() / "restaged";
  nlohmann::json metadata = WritePreparedPayload(prepared, kSupportedBuild);
  metadata["prepared_at"] = "2026-09-04T03:49:16Z";
  Write(prepared / kPayloadMetadataFile, metadata.dump(2) + "\n");
  std::filesystem::copy(prepared, restaged,
                        std::filesystem::copy_options::recursive);
  metadata["prepared_at"] = "2026-09-04T04:12:55Z";
  Write(restaged / kPayloadMetadataFile, metadata.dump(2) + "\n");

  PayloadStore store(store_root, compatibility);
  const PayloadStoreResult initial = store.Stage(prepared);
  ASSERT_TRUE(initial) << initial.error;
  const auto written_at =
      std::filesystem::last_write_time(initial.payload_directory);

  const PayloadStoreResult again = store.Stage(restaged);
  ASSERT_TRUE(again) << again.error;
  EXPECT_EQ(again.payload_id, initial.payload_id);
  EXPECT_EQ(std::filesystem::last_write_time(initial.payload_directory),
            written_at);
  EXPECT_FALSE(std::filesystem::exists(store_root / "quarantine"));
}

TEST_F(PayloadStoreTest, CollectsNothingWhileTheStoreIsUnreadable) {
  const std::string superseded = FakePayloadId('d');
  Write(store_root / "payloads" / superseded / "RobloxPlayer", "payload bytes");
  Write(store_root / "current.json", "{not json\n");

  PayloadStore store(store_root, compatibility);
  const PayloadGarbageResult collected = store.CollectGarbage({});
  EXPECT_FALSE(collected);
  EXPECT_TRUE(std::filesystem::exists(store_root / "payloads" / superseded));
}

TEST_F(PayloadStoreTest, StagesAndPromotesVerifiedExactPayload) {
  const nlohmann::json metadata =
      WritePreparedPayload(prepared, kSupportedBuild);
  PayloadStore store(store_root, compatibility);
  const PayloadStoreResult staged = store.Stage(prepared);
  ASSERT_TRUE(staged) << staged.error;
  const PayloadStoreResult promoted = store.Promote(staged.payload_id);
  ASSERT_TRUE(promoted) << promoted.error;
  const PayloadStoreResult current = store.VerifyCurrent();
  ASSERT_TRUE(current) << current.error;
  EXPECT_EQ(current.payload_id, kSupportedBuild.payload_id());
  EXPECT_EQ(current.client_version, kSupportedBuild.client_version);
  const nlohmann::json activation =
      nlohmann::json::parse(ReadFile(store_root / "current.json"));
  EXPECT_EQ(activation["version_name"], metadata["version_name"]);
  EXPECT_EQ(activation["client_version"], metadata["client_version"]);
  EXPECT_EQ(activation["macho_uuid"], metadata["macho_uuid"]);
  EXPECT_EQ(activation["payload_sha256"], metadata["sha256"]["executable"]);

  nlohmann::json tampered_activation = activation;
  tampered_activation["payload_sha256"] = std::string(64, '0');
  Write(store_root / "current.json", tampered_activation.dump(2) + "\n");
  const PayloadStoreResult tampered = store.VerifyCurrent();
  EXPECT_FALSE(tampered);
  EXPECT_EQ(tampered.error,
            "active payload manifest hash does not match payload");

  Write(store_root / "current.json", activation.dump(2) + "\n");
  const std::filesystem::path records = temporary.root() / "records";
  ASSERT_TRUE(store.VerifyCurrent(records));
  std::vector<std::string> recorded;
  for (const auto& entry : std::filesystem::directory_iterator(records)) {
    recorded.push_back(ReadFile(entry.path()));
  }
  ASSERT_EQ(recorded.size(), 1U);
  const std::string executable_sha256 = metadata["sha256"]["executable"];
  EXPECT_NE(recorded[0].find(executable_sha256), std::string::npos);

  const std::filesystem::path executable =
      current.payload_directory / kPayloadExecutable;
  ASSERT_EQ(chmod(executable.c_str(), 0600), 0);
  Write(executable, "Mach-o executable");
  const PayloadStoreResult rewritten = store.VerifyCurrent(records);
  EXPECT_FALSE(rewritten);
  EXPECT_EQ(rewritten.error, "current payload executable hash mismatch");
}

TEST_F(PayloadStoreTest, RestagesReadOnlyCorruptPayloadCollision) {
  WritePreparedPayload(prepared, kSupportedBuild);
  PayloadStore store(store_root, compatibility);
  const PayloadStoreResult initial = store.Stage(prepared);
  ASSERT_TRUE(initial) << initial.error;

  const std::filesystem::path stored_metadata =
      initial.payload_directory / kPayloadMetadataFile;
  MakeWritable(stored_metadata);
  Write(stored_metadata, "corrupt\n");
  ASSERT_EQ(chmod(stored_metadata.c_str(), 0400), 0);

  const PayloadStoreResult recovered = store.Stage(prepared);
  ASSERT_TRUE(recovered) << recovered.error;
  EXPECT_TRUE(VerifyPreparedPayload(recovered.payload_directory));

  std::error_code filesystem_error;
  std::filesystem::directory_iterator iterator(store_root / "quarantine",
                                               filesystem_error);
  ASSERT_FALSE(filesystem_error);
  ASSERT_NE(iterator, std::filesystem::directory_iterator());
  const auto quarantined_status = iterator->symlink_status(filesystem_error);
  ASSERT_FALSE(filesystem_error);
  EXPECT_EQ(
      quarantined_status.permissions() & std::filesystem::perms::owner_write,
      std::filesystem::perms::none);
  ++iterator;
  EXPECT_EQ(iterator, std::filesystem::directory_iterator());
}

// The test launches run the real client on the staged directory before
// promotion, a window in which the bytes can change.
TEST_F(PayloadStoreTest, PromoteRehashesBytesTamperedAfterStaging) {
  WritePreparedPayload(prepared, kSupportedBuild);
  PayloadStore store(store_root, compatibility);
  const PayloadStoreResult staged = store.Stage(prepared);
  ASSERT_TRUE(staged) << staged.error;

  const std::filesystem::path resource =
      staged.payload_directory / kPayloadFixtureResource;
  MakeWritable(resource);
  Write(resource, "tampered");

  const PayloadStoreResult promoted = store.Promote(staged.payload_id);
  EXPECT_FALSE(promoted);
  EXPECT_EQ(promoted.error, "payload app tree does not match metadata");
  EXPECT_FALSE(std::filesystem::exists(store_root / "current.json"));
}

TEST_F(PayloadStoreTest, PromoteRejectsAnExecutableTamperedAfterStaging) {
  WritePreparedPayload(prepared, kSupportedBuild);
  PayloadStore store(store_root, compatibility);
  const PayloadStoreResult staged = store.Stage(prepared);
  ASSERT_TRUE(staged) << staged.error;

  const std::filesystem::path executable =
      staged.payload_directory / kPayloadExecutable;
  MakeWritable(executable);
  Write(executable, "backdoored");

  const PayloadStoreResult promoted = store.Promote(staged.payload_id);
  EXPECT_FALSE(promoted);
  EXPECT_EQ(promoted.error,
            std::string("payload hash mismatch: ") + kPayloadExecutable);
  EXPECT_FALSE(std::filesystem::exists(store_root / "current.json"));
}

TEST_F(PayloadStoreTest, EmptyResultCannotReportFalsePromotion) {
  const PayloadStoreResult result;
  EXPECT_FALSE(result);
}

TEST_F(PayloadStoreTest, UnlistedBuildNeedsTwoTestLaunches) {
  const nlohmann::json metadata =
      WritePreparedPayload(prepared, kCandidateBuild, "new mach-o executable");
  const std::filesystem::path runtime =
      std::filesystem::canonical("/proc/self/exe");
  PayloadStore store(store_root, compatibility, runtime);
  const PayloadStoreResult staged = store.Stage(prepared);
  ASSERT_TRUE(staged) << staged.error;
  const std::string payload_id = kCandidateBuild.payload_id();
  ASSERT_EQ(staged.payload_id, payload_id);

  const PayloadStoreResult direct = store.Promote(payload_id);
  EXPECT_FALSE(direct);
  EXPECT_FALSE(std::filesystem::exists(store_root / "current.json"));

  const std::array<std::filesystem::path, 2> canary_logs = {
      temporary.root() / "canary-1.log",
      temporary.root() / "canary-2.log",
  };
  Write(canary_logs[0], "first independent test launch\n");
  EXPECT_FALSE(store.PromoteProbation(payload_id, canary_logs));
  EXPECT_FALSE(std::filesystem::exists(store_root / "current.json"));
  Write(canary_logs[1], "second independent test launch\n");

  const PayloadStoreResult promoted =
      store.PromoteProbation(payload_id, canary_logs);
  ASSERT_TRUE(promoted) << promoted.error;
  EXPECT_FALSE(promoted.approval_receipt.empty());
  const PayloadStoreResult current = store.VerifyCurrent();
  ASSERT_TRUE(current) << current.error;
  EXPECT_EQ(current.payload_id, payload_id);
  EXPECT_EQ(current.approval_receipt, promoted.approval_receipt);

  // A Nightcap rebuild does not invalidate a test launch of unchanged Roblox
  // bytes: the receipt still binds the two launches to this payload.
  nlohmann::json legacy_activation =
      nlohmann::json::parse(ReadFile(store_root / "current.json"));
  legacy_activation.erase("payload_sha256");
  Write(store_root / "current.json", legacy_activation.dump(2) + "\n");
  PayloadStore rebuilt_runtime_store(store_root, compatibility);
  const PayloadStoreResult cached = rebuilt_runtime_store.VerifyCurrent();
  ASSERT_TRUE(cached) << cached.error;
  EXPECT_EQ(cached.payload_id, payload_id);
  EXPECT_EQ(cached.approval_receipt, promoted.approval_receipt);
  const nlohmann::json activation =
      nlohmann::json::parse(ReadFile(store_root / "current.json"));
  EXPECT_EQ(activation["payload_sha256"], metadata["sha256"]["executable"]);

  // A receipt covers the bytes it was issued for and nothing else.
  const std::filesystem::path receipt = promoted.approval_receipt;
  MakeWritable(receipt);
  nlohmann::json forged = nlohmann::json::parse(ReadFile(receipt));
  forged["payload_sha256"] = std::string(64, '0');
  Write(receipt, forged.dump(2) + "\n");
  ASSERT_EQ(chmod(receipt.c_str(), 0444), 0);
  EXPECT_FALSE(store.VerifyCurrent());
}

}  // namespace
}  // namespace nightcap::update
