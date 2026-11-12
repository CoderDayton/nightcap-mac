// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/update_coordinator.h"

#include <gtest/gtest.h>
#include <spawn.h>
#include <sys/stat.h>

#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/update/elf_build_id.h"
#include "nightcap/update/file_digest_record.h"
#include "nightcap/update/payload_integrity.h"
#include "nightcap/update/state_file.h"
#include "update_test_support.h"

namespace nightcap::update {
namespace {

using namespace test_support;

// A second catalog build, between the two in the support header.
const ClientBuild kNewerListedBuild{"0.730.0.7300001",
                                    "version-bbbbbbbbbbbbbbbb",
                                    std::string(32, 'b')};

std::vector<SupportedPayloadProfile> CatalogFixture() {
  return {
      {"0.725.0.7251142", "version-d0cb1fa0deb3d916", std::string(32, 'd')},
      {kSupportedBuild.version_name, kSupportedBuild.client_version,
       kSupportedBuild.uuid},
      {kNewerListedBuild.version_name, kNewerListedBuild.client_version,
       kNewerListedBuild.uuid},
  };
}

const ProviderVersion kUnlistedLatest{kCandidateBuild.version_name,
                                      kCandidateBuild.client_version,
                                      {}};

PayloadStoreResult InstalledFixture(const ClientBuild& build) {
  PayloadStoreResult installed;
  installed.payload_id = build.payload_id();
  installed.version_name = build.version_name;
  installed.client_version = build.client_version;
  installed.build_id = build.uuid;
  return installed;
}

const ClientBuild kOldestListedBuild{"0.725.0.7251142",
                                     "version-d0cb1fa0deb3d916",
                                     std::string(32, 'd')};

TEST(UpdateCandidatePlanTest, FallsBackToTheNewestSupportedProfile) {
  const auto profiles = CatalogFixture();
  const PayloadStoreResult current = InstalledFixture(kOldestListedBuild);

  const std::vector<UpdateCandidatePlan> plans = PlanUpdateCandidates(
      profiles, profiles.back(), &kUnlistedLatest, current, current);

  ASSERT_EQ(plans.size(), 2U);
  EXPECT_EQ(plans[0].identity.client_version, kCandidateBuild.client_version);
  EXPECT_FALSE(plans[0].exact_supported);
  EXPECT_FALSE(plans[0].identity.exact_build_id.has_value());
  EXPECT_EQ(plans[1].identity.client_version, kNewerListedBuild.client_version);
  EXPECT_TRUE(plans[1].exact_supported);
  EXPECT_EQ(plans[1].identity.exact_build_id, kNewerListedBuild.uuid);
}

TEST(UpdateCandidatePlanTest, OffersTheLatestOnceWhenItIsExactSupported) {
  const auto profiles = CatalogFixture();
  const ProviderVersion latest{kNewerListedBuild.version_name,
                               kNewerListedBuild.client_version,
                               {}};
  const PayloadStoreResult current = InstalledFixture(kOldestListedBuild);

  const std::vector<UpdateCandidatePlan> plans =
      PlanUpdateCandidates(profiles, profiles.back(), &latest, current,
                           current);

  ASSERT_EQ(plans.size(), 1U);
  EXPECT_EQ(plans[0].identity.client_version, kNewerListedBuild.client_version);
  EXPECT_TRUE(plans[0].exact_supported);
}

TEST(UpdateCandidatePlanTest, NeverDowngradesARunnablePayload) {
  const auto profiles = CatalogFixture();
  const PayloadStoreResult current = InstalledFixture(kCandidateBuild);

  EXPECT_TRUE(PlanUpdateCandidates(profiles, profiles.back(), &kUnlistedLatest,
                                   current, current)
                  .empty());
  // The same holds when the provider cannot be reached at all.
  EXPECT_TRUE(PlanUpdateCandidates(profiles, profiles.back(), nullptr, current,
                                   current)
                  .empty());
}

// 0.1000 is newer than 0.999: versions compare by number, not as text.
TEST(UpdateCandidatePlanTest, ComparesVersionsNumerically) {
  const auto profiles = CatalogFixture();
  PayloadStoreResult current = InstalledFixture(kSupportedBuild);
  current.version_name = "0.999.0.9990001";
  const ProviderVersion latest{"0.1000.0.10000001", "version-1000100010001000",
                               {}};
  const auto plans = PlanUpdateCandidates(profiles, profiles.back(), &latest,
                                          current, current);
  ASSERT_EQ(plans.size(), 1U);
  EXPECT_EQ(plans[0].identity.version_name, latest.version_name);
}

TEST(UpdateCandidatePlanTest, InstallsTheSupportedProfileWithoutAProvider) {
  const auto profiles = CatalogFixture();
  const PayloadStoreResult current = InstalledFixture(kOldestListedBuild);

  const std::vector<UpdateCandidatePlan> plans =
      PlanUpdateCandidates(profiles, profiles.back(), nullptr, current,
                           current);

  ASSERT_EQ(plans.size(), 1U);
  EXPECT_EQ(plans[0].identity.client_version, kNewerListedBuild.client_version);
}

TEST(UpdateCandidatePlanTest, ReusesAnApprovedPayloadForTheSameVersion) {
  const auto profiles = CatalogFixture();
  PayloadStoreResult installed = InstalledFixture(kCandidateBuild);
  installed.approval_receipt = "approvals/candidate.json";

  const std::vector<UpdateCandidatePlan> plans =
      PlanUpdateCandidates(profiles, profiles.back(), &kUnlistedLatest,
                           PayloadStoreResult{}, installed);

  ASSERT_FALSE(plans.empty());
  EXPECT_EQ(plans[0].identity.client_version, kCandidateBuild.client_version);
  EXPECT_TRUE(plans[0].reuse_installed);
}

class CoordinatorProvider final : public ClientProvider {
 public:
  ProviderVersion latest{kNewerListedBuild.version_name,
                         kNewerListedBuild.client_version,
                         {}};
  mutable int downloads = 0;
  mutable int checks = 0;
  mutable std::vector<std::string> requested_versions;
  std::string_view name() const override { return "fixture"; }
  ProviderVersion CheckLatest() const override {
    ++checks;
    return latest;
  }
  ProviderDownloadResult DownloadExact(const ProviderVersion& version,
                                       const std::filesystem::path&,
                                       int) const override {
    ++downloads;
    requested_versions.push_back(version.client_version);
    return {{}, "fixture", "network unavailable"};
  }
};

void MakeWritable(const std::filesystem::path& path) {
  std::filesystem::permissions(path, std::filesystem::perms::owner_write,
                               std::filesystem::perm_options::add);
}

// Two catalog builds are staged and the older one is current.
class UpdateCoordinatorDownloadTest : public ::testing::Test {
 protected:
  void SetUp() override {
    paths.data_root = temporary.root() / "store";
    paths.cache_root = temporary.root() / "cache";
    paths.state_root = temporary.root() / "state";
    paths.config_file = temporary.root() / "config.yaml";
    paths.compatibility_manifest = temporary.root() / "compatibility.json";
    auto catalog = nlohmann::json::parse(CatalogJson(kSupportedBuild));
    catalog["profiles"].push_back(
        nlohmann::json::parse(CatalogJson(kNewerListedBuild))["profiles"][0]);
    Write(paths.compatibility_manifest, catalog.dump());
    PayloadStore store(paths.data_root, paths.compatibility_manifest);
    for (const ClientBuild* build : {&kSupportedBuild, &kNewerListedBuild}) {
      const auto prepared = temporary.root() / build->client_version;
      WritePreparedPayload(prepared, *build,
                           "executable-" + build->client_version);
      const auto staged = store.Stage(prepared);
      ASSERT_TRUE(staged) << staged.error;
    }
    ASSERT_TRUE(store.Promote(older));
  }

  std::string CurrentPayloadId() const {
    return nlohmann::json::parse(ReadFile(paths.data_root / "current.json"))
        ["payload_id"];
  }

  void CorruptExecutable(const std::string& payload_id) const {
    const auto executable =
        paths.data_root / "payloads" / payload_id / kPayloadExecutable;
    MakeWritable(executable);
    Write(executable, "corrupt");
  }

  TemporaryDirectory temporary;
  UpdatePaths paths;
  CoordinatorProvider provider;
  const std::string older = kSupportedBuild.payload_id();
  const std::string newer = kNewerListedBuild.payload_id();
};

TEST_F(UpdateCoordinatorDownloadTest,
       BackgroundDownloadNeverPromotesOrRunsCanaries) {
  const auto original = ReadFile(paths.data_root / "current.json");
  UpdateRequest request;
  request.download_only = true;
  const auto result = RunUpdate(paths, request, &provider);
  ASSERT_TRUE(result) << result.error;
  EXPECT_FALSE(result.changed);
  EXPECT_TRUE(result.stale);
  EXPECT_EQ(ReadFile(paths.data_root / "current.json"), original);
  EXPECT_EQ(provider.downloads, 0);
  const auto state = ReadStateFile(paths.data_root / "update.json");
  EXPECT_EQ(state["phase"], "ready");
  EXPECT_EQ(state["latest_downloaded"]["client_version"],
            kNewerListedBuild.client_version);
  EXPECT_EQ(state["active"]["client_version"], kSupportedBuild.client_version);
}

// A catalog build needs no test launch, and startup never asks Roblox for
// the latest version.
TEST_F(UpdateCoordinatorDownloadTest,
       StartupSwitchesToAStagedCatalogBuildWithoutDiscoveryOrALaunch) {
  const auto launched = temporary.root() / "launched";
  paths.runtime_binary = std::filesystem::read_symlink("/proc/self/exe");
  paths.runtime_launcher = temporary.root() / "launcher.sh";
  Write(paths.runtime_launcher,
        "#!/bin/sh\nprintf x >> '" + launched.string() + "'\nexit 1\n");
  ASSERT_EQ(chmod(paths.runtime_launcher.c_str(), 0700), 0);
  UpdateRequest request;
  request.startup_preflight = true;
  const auto result = RunUpdate(paths, request, &provider);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.changed);
  EXPECT_FALSE(result.stale);
  EXPECT_EQ(provider.checks, 0);
  EXPECT_EQ(provider.downloads, 0);
  EXPECT_FALSE(std::filesystem::exists(launched));
  EXPECT_EQ(CurrentPayloadId(), newer);
  EXPECT_FALSE(std::filesystem::exists(paths.data_root / "rejections"));
}

TEST_F(UpdateCoordinatorDownloadTest,
       ActivatesDownloadedReleaseWhenMetadataIsUnavailable) {
  UpdateRequest request;
  request.download_only = true;
  ASSERT_TRUE(RunUpdate(paths, request, &provider));
  provider.latest.error = "offline";
  request.download_only = false;
  request.run_canary = false;
  const auto result = RunUpdate(paths, request, &provider);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.changed);
  EXPECT_FALSE(result.stale);
  EXPECT_EQ(provider.downloads, 0);
  const auto state = ReadStateFile(paths.data_root / "update.json");
  EXPECT_EQ(state["metadata_status"], "unavailable");
  EXPECT_EQ(state["active"]["client_version"],
            kNewerListedBuild.client_version);
  EXPECT_TRUE(std::filesystem::exists(paths.data_root / "previous_good.json"));
}

TEST_F(UpdateCoordinatorDownloadTest,
       FreshStartupDownloadsTheSupportedVersionFirst) {
  paths.data_root = temporary.root() / "fresh-store";
  provider.latest = kUnlistedLatest;
  UpdateRequest request;
  request.startup_preflight = true;
  const auto result = RunUpdate(paths, request, &provider);
  EXPECT_FALSE(result);
  EXPECT_EQ(provider.checks, 0);
  EXPECT_EQ(provider.requested_versions,
            std::vector<std::string>{kNewerListedBuild.client_version});
  EXPECT_EQ(ReadStateFile(paths.data_root / "update.json")["metadata_status"],
            "deferred");
}

// Startup never learns the latest version; old payloads still go.
TEST_F(UpdateCoordinatorDownloadTest, UpToDateStartupCollectsSupersededPayloads) {
  PayloadStore store(paths.data_root, paths.compatibility_manifest);
  ASSERT_TRUE(store.Promote(newer));
  const auto superseded = paths.data_root / "payloads" / FakePayloadId('c');
  Write(superseded / "RobloxPlayer", "payload bytes");
  UpdateRequest request;
  request.startup_preflight = true;
  const auto result = RunUpdate(paths, request, &provider);
  ASSERT_TRUE(result) << result.error;
  EXPECT_EQ(provider.checks, 0);
  EXPECT_FALSE(std::filesystem::exists(superseded));
  EXPECT_TRUE(std::filesystem::exists(paths.data_root / "payloads" / older));
}

TEST_F(UpdateCoordinatorDownloadTest, RunnableStartupDoesNotDependOnTheNetwork) {
  PayloadStore store(paths.data_root, paths.compatibility_manifest);
  ASSERT_TRUE(store.Promote(newer));
  provider.latest = {{}, {}, "offline"};
  UpdateRequest request;
  request.startup_preflight = true;
  const auto result = RunUpdate(paths, request, &provider);
  ASSERT_TRUE(result) << result.error;
  EXPECT_FALSE(result.changed);
  EXPECT_EQ(provider.checks, 0);
  EXPECT_EQ(provider.downloads, 0);
  EXPECT_EQ(ReadStateFile(paths.data_root / "update.json")["phase"], "current");
}

TEST_F(UpdateCoordinatorDownloadTest,
       DisabledAutomaticUpdatesDoNotDownloadOrActivate) {
  Write(paths.config_file, "updates:\n  automatic: false\n");
  const auto original = ReadFile(paths.data_root / "current.json");
  UpdateRequest request;
  request.download_only = true;
  ASSERT_TRUE(RunUpdate(paths, request, &provider));
  EXPECT_EQ(provider.downloads, 0);
  EXPECT_EQ(ReadFile(paths.data_root / "current.json"), original);
  EXPECT_EQ(ReadStateFile(paths.data_root / "update.json")["phase"],
            "disabled");
}

// A nightly sharing this data activated a Roblox version this build's catalog
// lacks. With updates off, start the version it ran before instead of failing.
TEST_F(UpdateCoordinatorDownloadTest,
       DisabledUpdatesFallBackToThePreviousVersionThisBuildSupports) {
  {
    PayloadStore store(paths.data_root, paths.compatibility_manifest);
    ASSERT_TRUE(store.Promote(newer));
  }
  Write(paths.compatibility_manifest, CatalogJson(kSupportedBuild));
  Write(paths.config_file, "updates:\n  automatic: false\n");

  UpdateRequest request;
  request.startup_preflight = true;
  const auto result = RunUpdate(paths, request, &provider);

  ASSERT_TRUE(result) << result.error;
  EXPECT_EQ(result.payload_id, older);
  EXPECT_EQ(provider.downloads, 0);
  EXPECT_EQ(CurrentPayloadId(), older);
}

TEST_F(UpdateCoordinatorDownloadTest,
       DisabledUpdatesKeepTheCurrentVersionWhenThePreviousOneIsBroken) {
  {
    PayloadStore store(paths.data_root, paths.compatibility_manifest);
    ASSERT_TRUE(store.Promote(newer));
  }
  Write(paths.compatibility_manifest, CatalogJson(kSupportedBuild));
  Write(paths.config_file, "updates:\n  automatic: false\n");
  CorruptExecutable(older);
  const auto original = ReadFile(paths.data_root / "current.json");

  UpdateRequest request;
  request.startup_preflight = true;
  const auto result = RunUpdate(paths, request, &provider);

  EXPECT_FALSE(result);
  EXPECT_EQ(ReadFile(paths.data_root / "current.json"), original);
}

TEST_F(UpdateCoordinatorDownloadTest, RedownloadsACorruptedStagedCandidate) {
  const auto original = ReadFile(paths.data_root / "current.json");
  CorruptExecutable(newer);
  UpdateRequest request;
  request.download_only = true;
  const auto result = RunUpdate(paths, request, &provider);
  EXPECT_TRUE(result);
  EXPECT_TRUE(result.stale);
  EXPECT_EQ(provider.downloads, 1);
  EXPECT_EQ(ReadFile(paths.data_root / "current.json"), original);
  EXPECT_EQ(ReadStateFile(paths.data_root / "update.json")["phase"], "blocked");
}

// An interrupted download is kept so it can resume, but only for the release
// being downloaded now.
TEST_F(UpdateCoordinatorDownloadTest, DropsArchivesOfOtherReleases) {
  const auto archives = paths.cache_root / "downloads/native-updater/archives";
  const auto other = archives / "version-1500150015001500";
  Write(other / "version-1500150015001500-RobloxPlayer.zip", "partial");
  CorruptExecutable(newer);
  UpdateRequest request;
  request.download_only = true;
  RunUpdate(paths, request, &provider);
  ASSERT_EQ(provider.downloads, 1);
  EXPECT_FALSE(std::filesystem::exists(other));
}

TEST_F(UpdateCoordinatorDownloadTest,
       PreservesObservedVersionWhenProviderRegresses) {
  UpdateRequest request;
  request.download_only = true;
  ASSERT_TRUE(RunUpdate(paths, request, &provider));
  provider.latest = {kSupportedBuild.version_name,
                     kSupportedBuild.client_version,
                     {}};
  ASSERT_TRUE(RunUpdate(paths, request, &provider));
  const auto state = ReadStateFile(paths.data_root / "update.json");
  EXPECT_EQ(state["latest_seen"]["client_version"],
            kNewerListedBuild.client_version);
  EXPECT_EQ(state["latest_downloaded"]["client_version"],
            kNewerListedBuild.client_version);
  EXPECT_EQ(state["active"]["client_version"], kSupportedBuild.client_version);
  EXPECT_EQ(state["phase"], "ready");
}

// The background check runs every 30 minutes. A staged candidate whose files
// have not changed is not hashed again.
TEST_F(UpdateCoordinatorDownloadTest, RemembersTheDigestsOfAStagedCandidate) {
  UpdateRequest request;
  request.download_only = true;
  ASSERT_TRUE(RunUpdate(paths, request, &provider));
  const auto executable =
      paths.data_root / "payloads" / newer / kPayloadExecutable;
  struct stat status {};
  ASSERT_EQ(stat(executable.c_str(), &status), 0);
  const auto record = paths.cache_root / kFileDigestRecordDirectory /
                      (std::to_string(status.st_dev) + "-" +
                       std::to_string(status.st_ino));
  ASSERT_TRUE(std::filesystem::exists(record));
  // With a wrong remembered digest the candidate fails verification and is
  // downloaded again.
  std::string identity;
  {
    std::ifstream input(record);
    std::getline(input, identity);
  }
  Write(record, identity + "\n" + std::string(64, '0') + "\n");
  ASSERT_TRUE(RunUpdate(paths, request, &provider));
  EXPECT_EQ(provider.downloads, 1);
}

// The catalog build is current, and a build the catalog does not list is
// staged the way the background download leaves it.
class UpdateCoordinatorTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root = temporary.root() / "store";
    compatibility = temporary.root() / "compatibility.json";
    Write(compatibility, CatalogJson(kSupportedBuild));
    runtime = std::filesystem::canonical("/proc/self/exe");
    PayloadStore store(root, compatibility, runtime);
    WritePreparedPayload(temporary.root() / "prepared", kSupportedBuild);
    const auto active = store.Stage(temporary.root() / "prepared");
    ASSERT_TRUE(active) << active.error;
    active_id = active.payload_id;
    ASSERT_TRUE(store.Promote(active_id));
    WritePreparedPayload(temporary.root() / "newer-prepared", kCandidateBuild,
                         "newer mach-o executable");
    const auto staged = store.Stage(temporary.root() / "newer-prepared");
    ASSERT_TRUE(staged) << staged.error;
    newer_id = staged.payload_id;
    ASSERT_TRUE(store.VerifyCurrent());
    ASSERT_TRUE(WriteStateFile(
        root / "update.json",
        {{"schema_version", 1},
         {"latest_downloaded",
          {{"payload_id", newer_id},
           {"version_name", kCandidateBuild.version_name},
           {"client_version", kCandidateBuild.client_version}}}}));
    paths.config_file = temporary.root() / "config.yaml";
    Write(paths.config_file,
          "version: 1\nupdates:\n  automatic: true\n  source: apk-pure\n");
    paths.data_root = root;
    paths.cache_root = temporary.root() / "cache";
    paths.state_root = temporary.root() / "state";
    paths.compatibility_manifest = compatibility;
    paths.system_root = temporary.root() / "darwin-root";
    paths.runtime_binary = runtime;
    request.startup_preflight = true;
    request.check_latest = false;
    request.run_canary = true;
    script = temporary.root() / "canary.sh";
    WriteScript();
  }

  // A rejected launch is one where a client patch found no target.
  void WriteScript(bool accepted = true) {
    std::string log = kPassingLaunchLog;
    if (!accepted) {
      const std::string applied = "'no client self-update' applied";
      log.replace(log.find(applied), applied.size(),
                  "'no client self-update' skipped: client code differs");
    }
    Write(script, "#!/bin/sh\ncat <<'READY'\n" + log + "READY\n");
    ASSERT_EQ(chmod(script.c_str(), 0700), 0);
  }

  CanarySpawn Spawn(int initial_error = 0) {
    return [this, initial_error](pid_t* child, const char*,
                                 const posix_spawn_file_actions_t* actions,
                                 const posix_spawnattr_t* attributes,
                                 char* const arguments[],
                                 char* const environment[]) {
      ++spawns;
      if (spawns == 1 && initial_error != 0) return initial_error;
      return posix_spawn(child, script.c_str(), actions, attributes, arguments,
                         environment);
    };
  }

  // The marker name also carries a hash of the manifest and current payload,
  // so it is matched on everything else. Empty when there is none.
  std::filesystem::path Marker() const {
    const auto identity = ReadElfBuildId(paths.runtime_binary.string());
    EXPECT_TRUE(identity) << identity.error;
    const std::string prefix = newer_id + "-" + identity.build_id + "-";
    std::error_code error;
    for (const auto& entry :
         std::filesystem::directory_iterator(root / "rejections", error)) {
      const std::string name = entry.path().filename().string();
      if (name.starts_with(prefix) && name.ends_with(".txt")) {
        return entry.path();
      }
    }
    return {};
  }

  std::string CurrentId() const {
    PayloadStore store(root, compatibility, paths.runtime_binary);
    const auto current = store.VerifyCurrent();
    EXPECT_TRUE(current) << current.error;
    return current.payload_id;
  }

  void RejectOnce() {
    WriteScript(false);
    request.canary_spawn = Spawn();
    const auto result = RunUpdate(paths, request);
    ASSERT_TRUE(result) << result.error;
    EXPECT_FALSE(result.changed);
    EXPECT_EQ(result.payload_id, active_id);
    EXPECT_EQ(CurrentId(), active_id);
    EXPECT_EQ(spawns, 1);
    EXPECT_TRUE(std::filesystem::exists(Marker()));
    WriteScript();
  }

  CanaryOptions Options() const {
    CanaryOptions options;
    options.runtime_binary = paths.runtime_binary;
    options.payload_directory = root / "payloads" / newer_id;
    options.system_root = paths.system_root;
    options.cache_root = paths.cache_root;
    options.state_root = paths.state_root;
    options.timeout_seconds = 2;
    return options;
  }

  TemporaryDirectory temporary;
  std::filesystem::path root, compatibility, runtime;
  UpdatePaths paths;
  UpdateRequest request;
  std::filesystem::path script;
  std::string active_id, newer_id;
  int spawns = 0;
};

TEST_F(UpdateCoordinatorTest, UnlistedBuildBecomesCurrentAfterTwoLaunches) {
  request.canary_spawn = Spawn();
  const auto result = RunUpdate(paths, request);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.changed);
  EXPECT_EQ(result.payload_id, newer_id);
  EXPECT_EQ(spawns, 2);
  EXPECT_NE(result.message.find("passed two test launches"), std::string::npos)
      << result.message;
  PayloadStore store(root, compatibility, runtime);
  const auto current = store.VerifyCurrent();
  ASSERT_TRUE(current) << current.error;
  EXPECT_EQ(current.payload_id, newer_id);
  EXPECT_TRUE(std::filesystem::is_regular_file(current.approval_receipt));

  const auto again = RunUpdate(paths, request);
  ASSERT_TRUE(again) << again.error;
  EXPECT_FALSE(again.changed);
  EXPECT_EQ(spawns, 2);
}

TEST_F(UpdateCoordinatorTest, UnlistedBuildStaysOutWithoutItsTestLaunches) {
  request.canary_spawn = Spawn();
  request.run_canary = false;
  const auto result = RunUpdate(paths, request);
  ASSERT_TRUE(result) << result.error;
  EXPECT_FALSE(result.changed);
  EXPECT_EQ(CurrentId(), active_id);
  EXPECT_EQ(spawns, 0);
  EXPECT_NE(result.message.find("without its test launches"),
            std::string::npos)
      << result.message;
}

TEST_F(UpdateCoordinatorTest, BackgroundDownloadReportsARejectedCandidate) {
  RejectOnce();
  request.startup_preflight = false;
  request.download_only = true;
  const auto result = RunUpdate(paths, request);
  ASSERT_TRUE(result) << result.error;
  EXPECT_NE(result.message.find("already failed its test launch"),
            std::string::npos)
      << result.message;
  EXPECT_EQ(ReadStateFile(root / "update.json")["phase"], "blocked");
}

TEST_F(UpdateCoordinatorTest, RetriesTheSameCandidateOnNextStartupAfterEagain) {
  request.canary_spawn = Spawn(EAGAIN);
  const auto first = RunUpdate(paths, request);
  ASSERT_TRUE(first) << first.error;
  EXPECT_FALSE(first.changed);
  EXPECT_EQ(first.payload_id, active_id);
  EXPECT_EQ(CurrentId(), active_id);
  EXPECT_EQ(spawns, 1);
  EXPECT_FALSE(std::filesystem::exists(Marker()));

  const auto second = RunUpdate(paths, request);
  ASSERT_TRUE(second) << second.error;
  EXPECT_TRUE(second.changed);
  EXPECT_EQ(second.payload_id, newer_id);
  EXPECT_EQ(CurrentId(), newer_id);
  EXPECT_EQ(spawns, 3);
  EXPECT_FALSE(std::filesystem::exists(Marker()));
}

TEST_F(UpdateCoordinatorTest, StartupKeepsTheCurrentPayloadWhenUpdatesAreOff) {
  request.canary_spawn = Spawn();
  Write(paths.config_file,
        "version: 1\nupdates:\n  automatic: false\n  source: apk-pure\n");
  const auto off = RunUpdate(paths, request);
  ASSERT_TRUE(off) << off.error;
  EXPECT_FALSE(off.changed);
  EXPECT_EQ(off.payload_id, active_id);
  EXPECT_EQ(CurrentId(), active_id);
  EXPECT_EQ(spawns, 0);
  EXPECT_NE(off.message.find("updates are disabled"), std::string::npos);

  Write(paths.config_file,
        "version: 1\nupdates:\n  automatic: true\n  source: apk-pure\n");
  const auto on = RunUpdate(paths, request);
  ASSERT_TRUE(on) << on.error;
  EXPECT_TRUE(on.changed);
  EXPECT_EQ(CurrentId(), newer_id);
}

TEST_F(UpdateCoordinatorTest, RealRejectionIsFilteredOnNextStartup) {
  RejectOnce();
  const auto second = RunUpdate(paths, request);
  ASSERT_TRUE(second) << second.error;
  EXPECT_FALSE(second.changed);
  EXPECT_EQ(second.payload_id, active_id);
  EXPECT_EQ(CurrentId(), active_id);
  EXPECT_EQ(spawns, 1);
  EXPECT_TRUE(std::filesystem::exists(Marker()));
  EXPECT_NE(second.message.find("already failed"), std::string::npos);
}

// Another build sharing this data, such as the nightly, re-activates the same
// Roblox version with a new timestamp. The rejection must still hold.
TEST_F(UpdateCoordinatorTest, RejectionHoldsWhenTheSameVersionIsReactivated) {
  RejectOnce();
  auto manifest = nlohmann::json::parse(ReadFile(root / "current.json"));
  ASSERT_TRUE(manifest.contains("activated_at_epoch"));
  manifest["activated_at_epoch"] =
      manifest["activated_at_epoch"].get<std::int64_t>() + 60;
  Write(root / "current.json", manifest.dump(2) + "\n");
  const auto second = RunUpdate(paths, request);
  ASSERT_TRUE(second) << second.error;
  EXPECT_EQ(CurrentId(), active_id);
  EXPECT_EQ(spawns, 1);
  EXPECT_NE(second.message.find("already failed"), std::string::npos);
}

// A new Nightcap may run a client the last one could not.
TEST_F(UpdateCoordinatorTest, DifferentRuntimeBuildIdRetriesRejectedCandidate) {
  RejectOnce();
  const auto old_marker = Marker();
  const auto original = ReadElfBuildId(paths.runtime_binary.string());
  const auto different = std::filesystem::canonical("/usr/bin/true");
  const auto identity = ReadElfBuildId(different.string());
  ASSERT_TRUE(original) << original.error;
  ASSERT_TRUE(identity) << identity.error;
  ASSERT_NE(identity.build_id, original.build_id);
  paths.runtime_binary = different;
  EXPECT_FALSE(std::filesystem::exists(Marker()));
  const auto result = RunUpdate(paths, request);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.changed);
  EXPECT_EQ(CurrentId(), newer_id);
  EXPECT_EQ(spawns, 3);
  EXPECT_TRUE(std::filesystem::exists(old_marker));
  EXPECT_FALSE(std::filesystem::exists(Marker()));
}

TEST_F(UpdateCoordinatorTest, ExplicitUpdateCanRetryARejectedCandidate) {
  RejectOnce();
  request.startup_preflight = false;
  const auto result = RunUpdate(paths, request);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.changed);
  EXPECT_EQ(result.payload_id, newer_id);
  EXPECT_EQ(CurrentId(), newer_id);
  EXPECT_EQ(spawns, 3);
}

// With nothing runnable, startup installs the catalog build; an unlisted
// download waits for a session that can fall back.
TEST_F(UpdateCoordinatorTest, StartupFirstInstallUsesTheCatalogBuild) {
  RejectOnce();
  ASSERT_TRUE(std::filesystem::remove(root / "current.json"));
  const auto result = RunUpdate(paths, request);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.changed);
  EXPECT_EQ(result.payload_id, active_id);
  EXPECT_EQ(CurrentId(), active_id);
  EXPECT_EQ(spawns, 1);
}

TEST_F(UpdateCoordinatorTest, NonEagainSpawnErrorKeepsExistingRejectionPolicy) {
  request.canary_spawn = Spawn(ENOEXEC);
  const auto first = RunUpdate(paths, request);
  ASSERT_TRUE(first) << first.error;
  EXPECT_FALSE(first.changed);
  EXPECT_EQ(first.payload_id, active_id);
  EXPECT_EQ(spawns, 1);
  EXPECT_TRUE(std::filesystem::exists(Marker()));
  request.canary_spawn = Spawn();
  const auto second = RunUpdate(paths, request);
  ASSERT_TRUE(second) << second.error;
  EXPECT_FALSE(second.changed);
  EXPECT_EQ(CurrentId(), active_id);
  EXPECT_EQ(spawns, 1);
}

TEST_F(UpdateCoordinatorTest, CanaryReportsSpawnEagainAndCleansItsWorkspace) {
  auto options = Options();
  options.spawn = Spawn(EAGAIN);
  const auto result = RunReadinessCanary(options);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.spawn_error, EAGAIN);
  EXPECT_EQ(result.exit_code, -1);
  EXPECT_FALSE(result.error.empty());
  EXPECT_EQ(spawns, 1);
  EXPECT_TRUE(std::filesystem::is_regular_file(result.log_path));
  EXPECT_EQ(CurrentId(), active_id);
  for (const auto& entry :
       std::filesystem::directory_iterator(paths.cache_root)) {
    EXPECT_NE(entry.path().filename().string().find(".native-update-canary"),
              0U);
  }
  EXPECT_FALSE(std::filesystem::exists(Marker()));
}

TEST_F(UpdateCoordinatorTest, CanaryFailureBeforeSpawnHasNoSpawnError) {
  auto options = Options();
  options.spawn = Spawn(EAGAIN);
  options.timeout_seconds = 0;
  const auto result = RunReadinessCanary(options);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.spawn_error, 0);
  EXPECT_EQ(result.exit_code, -1);
  EXPECT_FALSE(result.error.empty());
  EXPECT_EQ(spawns, 0);
}

}  // namespace
}  // namespace nightcap::update
