// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/socket.h>

#include <algorithm>
#include <functional>

#include "update/io/file_lock.h"
#include "update/roblox/provider.h"
#include "update/core/run_update.h"
#include "update/core/state_file.h"
#include "update/test_support.h"

namespace nightcap::update {
namespace {

using testing::ClientVersion;
using testing::ReadText;
using testing::TempDir;
using testing::WriteText;

constexpr char kOld[] = "0.746.0.1";
constexpr char kNew[] = "0.747.0.1";
constexpr char kNewer[] = "0.748.0.1";

class Harness {
public:
    Harness() {
        executable_ = testing::FixtureExecutable();
        if (executable_) uuid_ = testing::FixtureUuid(*executable_);
        env_.data_root = dir_ / "data";
        env_.cache_root = dir_ / "cache";
        env_.state_root = dir_ / "state";
        env_.config_file = dir_ / "config.yaml";
        env_.catalog_path = dir_ / "catalog.json";
        env_.system_root = dir_ / "system";
        env_.canary_launcher = dir_ / "nightcap";
        env_.runtime_binary = dir_ / "nightcap";
        env_.runtime_identity = RuntimeIdentity{std::string(64, 'a'), std::string(40, 'b')};
        env_.environment = [](std::string_view) { return std::optional<std::string>(); };
        env_.discover = [this]() -> Result<ReleaseInfo> {
            if (!discover_ok_) return fail("offline");
            return release_;
        };
        env_.download = [this](RunContext&, const Candidate& candidate, const Path& destination) -> Result<void> {
            ++downloads_;
            if (!download_error_.empty()) return fail(download_error_);
            const auto it = zips_.find(candidate.release.client_version);
            if (it == zips_.end()) return fail("no such archive");
            std::filesystem::create_directories(destination.parent_path());
            std::filesystem::copy_file(it->second, destination, std::filesystem::copy_options::overwrite_existing);
            return {};
        };
        env_.canary_runner = [this](const CanarySpawn& spawn) {
            ++canaries_;
            lock_text_during_canary_ = ReadText(env_.data_root / ".native-update.lock");
            std::ofstream(spawn.log_path, std::ios::app) << canary_log_;
            CanaryRunResult result;
            result.spawn_error = canary_spawn_error_;
            result.code = canary_code_;
            return result;
        };
        canary_log_ =
            "[nightcap] patch 'inert crash reporter' applied\n[nightcap] patch 'no client self-update' applied\n"
            "[nightcap] every client pattern found\n"
            "[window] first Roblox frame presented\n[window] SwapBuffers #20\n[window] automatic exit requested\n";
        std::filesystem::create_directories(env_.data_root);
    }

    ~Harness() {
        SetFaultHook(nullptr);
        SetFreeSpaceFunction(nullptr);
        ResetCrashed();
    }

    bool ready() const { return executable_.has_value(); }

    void Catalog(const std::vector<std::string>& listed) {
        std::vector<std::tuple<std::string, std::string, std::string, std::string>> rows;
        for (const std::string& version : listed) {
            rows.emplace_back(version, VersionFor(version), uuid_, Sha256Hex(*executable_));
        }
        testing::WriteCatalog(env_.catalog_path, rows);
    }

    std::string VersionFor(const std::string& version) const {
        if (version == kOld) return ClientVersion('a');
        if (version == kNew) return ClientVersion('b');
        return ClientVersion('c');
    }

    ReleaseInfo AddBuild(const std::string& version) {
        const std::string client = VersionFor(version);
        testing::WriteZip(dir_ / "zips" / (client + ".zip"), testing::ClientItems(version, *executable_));
        zips_[client] = (dir_ / "zips" / (client + ".zip")).string();
        return ReleaseFor(version, client);
    }

    testing::BuiltPayload Install(const std::string& version, bool current = true, bool listed_uuid = true) {
        const char digit = VersionFor(version)[8];
        auto built = testing::BuildPayload(env_.data_root, version, digit, listed_uuid ? uuid_ : std::string(32, digit),
                                           listed_uuid ? *executable_ : "binary-" + version);
        if (current)
            WriteText(env_.data_root / "current.json", DumpJson(testing::ManifestFor(built.metadata, "", 100)));
        return built;
    }

    RunOutcome Run(RunOptions options = {}) {
        RobloxProduct product(env_);
        RunServices services;
        services.cache_dir = env_.cache_root / "update";
        services.progress = progress_;
        return RunUpdate(product, options, services);
    }

    nlohmann::json State() const { return LoadStateOrEmpty(env_.data_root / "update.json"); }
    nlohmann::json Current() const {
        return nlohmann::json::parse(ReadText(env_.data_root / "current.json"), nullptr, false);
    }
    std::vector<std::string> Entries(const Path& dir) const {
        std::vector<std::string> names;
        std::error_code error;
        for (std::filesystem::directory_iterator it(dir, error), end; !error && it != end; it.increment(error)) {
            names.push_back(it->path().filename().string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }
    std::size_t Markers() const {
        return std::filesystem::exists(env_.data_root / "rejections") ? Entries(env_.data_root / "rejections").size()
                                                                      : 0;
    }

    TempDir dir_;
    RobloxEnvironment env_;
    std::optional<std::string> executable_;
    std::string uuid_;
    ReleaseInfo release_;
    bool discover_ok_ = true;
    std::map<std::string, std::string> zips_;
    std::string download_error_;
    int downloads_ = 0;
    int canaries_ = 0;
    int canary_spawn_error_ = 0;
    int canary_code_ = 0;
    std::string canary_log_;
    std::string lock_text_during_canary_;
    Progress progress_;
};

#define REQUIRE_FIXTURE(harness) \
    if (!(harness).ready()) GTEST_SKIP() << "the Mach-O fixture is not built"

TEST(Flow, NothingToDoWhenCurrentIsPreferred) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    RunOptions options;
    options.no_latest_check = true;
    const RunOutcome outcome = h.Run(options);
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_EQ(outcome.message, std::string("Roblox ") + kOld + " is installed");
    EXPECT_EQ(h.downloads_, 0);
    EXPECT_EQ(h.State()["phase"], "current");
    EXPECT_EQ(h.State()["active"]["version_name"], kOld);
}

TEST(Flow, ListedLatestInstallsWithoutCanary) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld, kNew});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    int sockets[2];
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets), 0);
    h.progress_ = Progress(sockets[0]);
    const RunOutcome outcome = h.Run();
    ASSERT_EQ(outcome.exit_code, 0) << outcome.message;
    EXPECT_EQ(outcome.message.rfind("installed Roblox " + std::string(kNew), 0), 0u) << outcome.message;
    EXPECT_EQ(h.canaries_, 0);
    EXPECT_EQ(h.downloads_, 1);
    EXPECT_EQ(h.Current()["version_name"], kNew);
    EXPECT_FALSE(h.Current().contains("approval_path"));
    EXPECT_EQ(nlohmann::json::parse(ReadText(h.env_.data_root / "previous_good.json"))["version_name"], kOld);
    EXPECT_TRUE(h.Entries(h.env_.cache_root / "update" / "archives").empty() ||
                h.Entries(h.env_.cache_root / "update" / "archives").size() <= 0u);
    for (const std::string& name : h.Entries(h.env_.data_root / "payloads")) EXPECT_NE(name.rfind(".stage-", 0), 0u);
    EXPECT_EQ(h.State()["latest_seen"]["version_name"], kNew);
    EXPECT_EQ(h.State()["metadata_status"], "available");
    std::string seen;
    char buffer[4096];
    while (true) {
        const ssize_t count = recv(sockets[1], buffer, sizeof(buffer), MSG_DONTWAIT);
        if (count <= 0) break;
        EXPECT_EQ(buffer[0], 'P');
        seen += std::string(buffer + 1, static_cast<std::size_t>(count) - 1) + "|";
    }
    for (const char* text :
         {"Checking Roblox...", "Downloading Roblox...", "Verifying Roblox...", "Installing Roblox..."}) {
        EXPECT_NE(seen.find(text), std::string::npos) << text << " in " << seen;
    }
    close(sockets[0]);
    close(sockets[1]);
}

TEST(Flow, AnUnlistedBuildBecomesCurrentAfterTwoCanaries) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    const RunOutcome started = h.Run();
    ASSERT_EQ(started.exit_code, 0) << started.message;
    EXPECT_NE(started.message.find("passed two test launches and is current"), std::string::npos) << started.message;
    EXPECT_EQ(h.canaries_, 2);
    EXPECT_EQ(h.lock_text_during_canary_, std::to_string(getpid()) + "\n");
    const nlohmann::json current = h.Current();
    EXPECT_EQ(current["version_name"], kNew);
    ASSERT_TRUE(current.contains("approval_path"));
    EXPECT_EQ(h.downloads_, 1);
    RobloxProduct product(h.env_);
    Store store = product.OpenStore(std::chrono::seconds(2));
    EXPECT_TRUE(product.VerifyCurrent(store));
    EXPECT_EQ(nlohmann::json::parse(ReadText(h.env_.data_root / "previous_good.json"))["version_name"], kOld);
    EXPECT_EQ(h.Entries(h.env_.data_root / "approvals").size(), 3u);
}

TEST(Flow, FailingCanaryWritesMarkerAndKeepsCurrent) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    h.canary_log_ = "boom\n";
    const RunOutcome outcome = h.Run();
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_NE(outcome.message.find("kept Roblox " + std::string(kOld)), std::string::npos) << outcome.message;
    EXPECT_NE(outcome.message.find("was rejected"), std::string::npos) << outcome.message;
    EXPECT_NE(outcome.message.find("log: "), std::string::npos);
    EXPECT_EQ(h.Current()["version_name"], kOld);
    EXPECT_EQ(h.Markers(), 1u);
    EXPECT_EQ(h.canaries_, 1);
    RunOptions automatic;
    automatic.automatic = true;
    const RunOutcome again = h.Run(automatic);
    EXPECT_NE(again.message.find("already failed its test launch with this Nightcap"), std::string::npos)
        << again.message;
    EXPECT_EQ(h.canaries_, 1);
}

TEST(Flow, SpawnEagainRecordsNothing) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    h.canary_spawn_error_ = EAGAIN;
    const RunOutcome outcome = h.Run();
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_NE(outcome.message.find("could not be prepared"), std::string::npos) << outcome.message;
    EXPECT_EQ(h.Markers(), 0u);
    EXPECT_EQ(h.Current()["version_name"], kOld);
}

TEST(Flow, SkipCanaryRefusesUnlistedBuilds) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    RunOptions options;
    options.skip_canary = true;
    const RunOutcome outcome = h.Run(options);
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_NE(outcome.message.find("cannot become current without its test launches"), std::string::npos)
        << outcome.message;
    EXPECT_EQ(h.canaries_, 0);
    EXPECT_EQ(h.Current()["version_name"], kOld);
}

TEST(Flow, AutomaticFalsePaths) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    WriteText(h.env_.config_file, "updates:\n  automatic: false\n");
    RunOptions startup;
    startup.startup_preflight = true;
    const RunOutcome nothing = h.Run(startup);
    EXPECT_EQ(nothing.exit_code, 1);
    EXPECT_EQ(nothing.message, "no runnable payload is installed and automatic updates are disabled");
    const auto built = h.Install(kOld, false);
    WriteText(h.env_.data_root / "previous_good.json", DumpJson(testing::ManifestFor(built.metadata, "", 100)));
    const RunOutcome rolled = h.Run(startup);
    EXPECT_EQ(rolled.exit_code, 0) << rolled.message;
    EXPECT_EQ(rolled.message, std::string("automatic Roblox updates are disabled; using the installed Roblox ") + kOld +
                                  " this version supports");
    EXPECT_EQ(h.Current()["version_name"], kOld);
    const RunOutcome kept = h.Run(startup);
    EXPECT_EQ(kept.message, "automatic Roblox updates are disabled");
    RunOptions automatic;
    automatic.automatic = true;
    EXPECT_EQ(h.Run(automatic).message, "automatic Roblox updates are disabled");
    EXPECT_EQ(h.downloads_, 0);
}

TEST(Flow, DiscoveryFailureWarnsAndContinues) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.discover_ok_ = false;
    const RunOutcome outcome = h.Run();
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_EQ(h.State()["metadata_status"], "unavailable");
    EXPECT_EQ(outcome.message, std::string("Roblox ") + kOld + " is installed");
}

TEST(Flow, StaleWhenTheNewerBuildCannotBePrepared) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.release_ = ReleaseFor(kNewer, ClientVersion('c'));
    h.download_error_ = "boom";
    const RunOutcome outcome = h.Run();
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_NE(outcome.message.find("could not be prepared: boom"), std::string::npos) << outcome.message;
    EXPECT_NE(outcome.message.find(std::string(kNewer) + " is published, so this session can be rejected as outdated"),
              std::string::npos);
    EXPECT_EQ(h.State()["stale"], true);
    EXPECT_EQ(h.State()["phase"], "blocked");
}

TEST(Flow, AListedBuildWithOtherBytesIsRefused) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld, kNew});
    h.Install(kOld);
    const std::string client = h.VersionFor(kNew);
    const Path zip = h.dir_ / "zips" / (client + ".zip");
    testing::WriteZip(zip, testing::ClientItems(kNew, *h.executable_ + "patched"));
    h.zips_[client] = zip.string();
    h.release_ = ReleaseFor(kNew, client);
    const RunOutcome outcome = h.Run();
    EXPECT_NE(outcome.message.find("not the catalog's build"), std::string::npos) << outcome.message;
    EXPECT_EQ(h.canaries_, 0);
    EXPECT_EQ(h.Current()["version_name"], kOld);
}

TEST(Flow, NoCurrentAndNothingInstallableFails) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.download_error_ = "no route";
    const RunOutcome outcome = h.Run();
    EXPECT_EQ(outcome.exit_code, 1);
    EXPECT_EQ(outcome.message.rfind("no Roblox payload could be installed; Roblox " + std::string(kOld), 0), 0u)
        << outcome.message;
    EXPECT_NE(outcome.message.find("could not be prepared: no route"), std::string::npos);
    EXPECT_EQ(h.State()["phase"], "error");
}

TEST(Flow, HeldBackBlocksReinstallUntilNewerVersionIsDiscovered) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    const auto staged = h.Install(kNew, false, false);
    nlohmann::json state = {
        {"schema_version", 1},
        {"latest_downloaded",
         PayloadSummary{staged.metadata.payload_id(), kNew, staged.metadata.client_version}.ToJson()},
        {"held_back", PayloadSummary{staged.metadata.payload_id(), kNew, staged.metadata.client_version}.ToJson()}};
    WriteText(h.env_.data_root / "update.json", DumpJson(state), 0600);
    RunOptions startup;
    startup.startup_preflight = true;
    const RunOutcome blocked = h.Run(startup);
    EXPECT_EQ(blocked.message, std::string("Roblox ") + kOld + " is installed");
    EXPECT_EQ(h.canaries_, 0);
    EXPECT_TRUE(h.State().contains("held_back"));
    h.release_ = ReleaseFor(kNewer, ClientVersion('c'));
    h.download_error_ = "stop here";
    (void)h.Run();
    EXPECT_FALSE(h.State().contains("held_back"));
}

TEST(Flow, AnAutomaticInstallKeepsARollbackUntilANewerBuild) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld, kNew});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    const std::string held = PayloadSummary{"version-held", kNew, h.VersionFor(kNew)}.ToJson().dump();
    WriteText(h.env_.data_root / "update.json", std::string(R"({"schema_version":1,"held_back":)") + held + "}", 0600);
    RunOptions automatic;
    automatic.automatic = true;
    const RunOutcome kept = h.Run(automatic);
    EXPECT_EQ(kept.exit_code, 0) << kept.message;
    EXPECT_EQ(h.downloads_, 0);
    EXPECT_EQ(h.Current()["version_name"], kOld);
    EXPECT_TRUE(h.State().contains("held_back"));
    h.Catalog({kOld, kNew, kNewer});
    h.release_ = h.AddBuild(kNewer);
    const RunOutcome newer = h.Run(automatic);
    ASSERT_EQ(newer.exit_code, 0) << newer.message;
    EXPECT_EQ(h.Current()["version_name"], kNewer);
    EXPECT_FALSE(h.State().contains("held_back"));
}

TEST(Flow, AssessSizesTheDownloadOnlyWhileRobloxIsMissing) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kNew});
    h.release_ = h.AddBuild(kNew);
    std::vector<std::string> asked;
    h.env_.measure = [&](const ReleaseInfo& release) -> Result<std::uint64_t> {
        asked.push_back(release.url);
        return 160396112;
    };
    const auto assess = [&](bool online) {
        RobloxProduct product(h.env_);
        Store store = product.OpenStore(std::chrono::seconds(2));
        return product.Assess(store, online);
    };
    const auto missing = assess(true);
    ASSERT_TRUE(missing) << missing.error().message;
    EXPECT_EQ(missing->state, RobloxState::kMissing);
    EXPECT_EQ(missing->download_size, std::optional<std::uint64_t>(160396112));
    ASSERT_EQ(asked.size(), 1u);
    EXPECT_NE(asked[0].find(h.release_.client_version), std::string::npos) << asked[0];
    const auto offline = assess(false);
    ASSERT_TRUE(offline);
    EXPECT_FALSE(offline->download_size) << "an offline check asks nothing";
    h.env_.measure = [&](const ReleaseInfo&) -> Result<std::uint64_t> { return fail("no answer"); };
    const auto unmeasured = assess(true);
    ASSERT_TRUE(unmeasured) << "a size that can't be read never fails the check";
    EXPECT_FALSE(unmeasured->download_size);
    h.Install(kNew);
    h.env_.measure = [&](const ReleaseInfo& release) -> Result<std::uint64_t> {
        asked.push_back(release.url);
        return 1;
    };
    const auto installed = assess(true);
    ASSERT_TRUE(installed);
    EXPECT_FALSE(installed->download_size);
    EXPECT_EQ(asked.size(), 1u) << "an installed Roblox is never sized";
}

TEST(Flow, AssessNamesABuildThisNightcapRejected) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    const auto assess = [&] {
        RobloxProduct product(h.env_);
        Store store = product.OpenStore(std::chrono::seconds(2));
        return product.Assess(store, true);
    };
    const auto before = assess();
    ASSERT_TRUE(before) << before.error().message;
    EXPECT_EQ(before->state, RobloxState::kAvailable);
    EXPECT_FALSE(before->newest_rejected);
    h.canary_log_ = "[nightcap] client patterns missing: render scale\n";
    ASSERT_EQ(h.Run().exit_code, 0);
    ASSERT_EQ(h.Markers(), 1u);
    const auto after = assess();
    ASSERT_TRUE(after) << after.error().message;
    EXPECT_EQ(after->newest, kNew);
    EXPECT_TRUE(after->newest_rejected);
    h.Catalog({kOld, kNew});
    const auto listed = assess();
    ASSERT_TRUE(listed);
    EXPECT_FALSE(listed->newest_rejected);
}

TEST(Flow, CleanStartRemovesLeftovers) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    const auto built = h.Install(kOld);
    WriteText(h.env_.data_root / "payloads" / ".stage-version-x-9-9" / "RobloxPlayer.app" / "f", "partial");
    WriteText(h.env_.data_root / ".manifest-9-9", "{}");
    WriteText(h.env_.data_root / "approvals" / ".approval-9-9", "{}");
    WriteText(h.env_.cache_root / "update" / "canary-ABCDEF" / "home" / "f", "x");
    WriteText(h.env_.cache_root / "downloads" / "native-updater" / ".update-ABCDEF" / "f", "x");
    WriteText(h.env_.cache_root / "downloads" / "native-updater" / ".native-update-canary-ABCDEF" / "f", "x");
    RunOptions options;
    options.no_latest_check = true;
    EXPECT_EQ(h.Run(options).exit_code, 0);
    EXPECT_EQ(h.Entries(h.env_.data_root / "payloads"), std::vector<std::string>{built.metadata.payload_id()});
    EXPECT_FALSE(std::filesystem::exists(h.env_.data_root / ".manifest-9-9"));
    EXPECT_FALSE(std::filesystem::exists(h.env_.data_root / "approvals" / ".approval-9-9"));
    EXPECT_FALSE(std::filesystem::exists(h.env_.cache_root / "update" / "canary-ABCDEF"));
    EXPECT_FALSE(std::filesystem::exists(h.env_.cache_root / "downloads" / "native-updater" / ".update-ABCDEF"));
    EXPECT_FALSE(
        std::filesystem::exists(h.env_.cache_root / "downloads" / "native-updater" / ".native-update-canary-ABCDEF"));
}

TEST(Flow, InterruptedPromotionIsResolvedAtStart) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    const auto built = h.Install(kOld);
    const std::string bytes = ReadText(h.env_.data_root / "current.json");
    WriteText(h.env_.data_root / "previous_good.json", bytes);
    WriteText(h.env_.data_root / ".previous_good-recovery.absent", "");
    RunOptions options;
    options.no_latest_check = true;
    EXPECT_EQ(h.Run(options).exit_code, 0);
    EXPECT_FALSE(std::filesystem::exists(h.env_.data_root / "previous_good.json"));
    EXPECT_FALSE(std::filesystem::exists(h.env_.data_root / ".previous_good-recovery.absent"));
    (void)built;
}

TEST(Flow, UnreadableManifestStopsTheRunAndKeepsPayloads) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.Install(kNew, false);
    WriteText(h.env_.data_root / "current.json", "{ broken");
    const RunOutcome outcome = h.Run();
    EXPECT_EQ(outcome.exit_code, 1);
    EXPECT_NE(outcome.message.find("current.json"), std::string::npos) << outcome.message;
    EXPECT_EQ(h.Entries(h.env_.data_root / "payloads").size(), 2u);
    EXPECT_EQ(ReadText(h.env_.data_root / "current.json"), "{ broken");
}

TEST(Flow, GcRemovesSupersededPayloadsAfterAnInstall) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld, kNew});
    const auto older = h.Install(kOld);
    h.Install(kNewer, false);
    h.release_ = h.AddBuild(kNew);
    const RunOutcome outcome = h.Run();
    ASSERT_EQ(outcome.exit_code, 0) << outcome.message;
    EXPECT_NE(outcome.message.find("superseded payload(s)"), std::string::npos) << outcome.message;
    const auto remaining = h.Entries(h.env_.data_root / "payloads");
    EXPECT_EQ(remaining.size(), 2u);
    EXPECT_TRUE(std::find(remaining.begin(), remaining.end(), older.metadata.payload_id()) != remaining.end());
}

TEST(Flow, KeepOldPayloadsSkipsGc) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.Install(kNewer, false);
    setenv("NIGHTCAP_KEEP_OLD_PAYLOADS", "1", 1);
    RunOptions options;
    options.no_latest_check = true;
    EXPECT_EQ(h.Run(options).exit_code, 0);
    unsetenv("NIGHTCAP_KEEP_OLD_PAYLOADS");
    EXPECT_EQ(h.Entries(h.env_.data_root / "payloads").size(), 2u);
}

TEST(Flow, KilledExtractionLeavesStageThatNextRunRemoves) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    SetFaultHook(
        [](std::string_view point) { return point == "extract.file:1" ? FaultAction::kCrash : FaultAction::kNone; });
    (void)h.Run();
    SetFaultHook(nullptr);
    ResetCrashed();
    bool stage_left = false;
    for (const std::string& name : h.Entries(h.env_.data_root / "payloads"))
        stage_left |= name.rfind(".stage-", 0) == 0;
    EXPECT_TRUE(stage_left);
    EXPECT_EQ(h.Current()["version_name"], kOld);
    const RunOutcome again = h.Run();
    EXPECT_EQ(again.exit_code, 0) << again.message;
    for (const std::string& name : h.Entries(h.env_.data_root / "payloads")) EXPECT_NE(name.rfind(".stage-", 0), 0u);
    EXPECT_EQ(h.Entries(h.env_.data_root / "payloads").size(), 2u);
}

TEST(Flow, CorruptedStagedFileIsRefusedAtActivation) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld, kNew});
    h.Install(kOld);
    const auto staged = h.Install(kNew, false);
    const std::string id = staged.metadata.payload_id();
    WriteText(h.env_.data_root / "update.json",
              DumpJson(
                  {{"schema_version", 1},
                   {"latest_downloaded", PayloadSummary{id, kNew, staged.metadata.client_version}.ToJson()}}),
              0600);
    h.discover_ok_ = false;
    const Path resource =
        h.env_.data_root / "payloads" / id / "RobloxPlayer.app" / "Contents" / "Resources" / "content.txt";
    chmod(resource.parent_path().c_str(), 0755);
    WriteText(resource, "tampered", 0444);
    RunOptions startup;
    startup.startup_preflight = true;
    const RunOutcome outcome = h.Run(startup);
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_NE(outcome.message.find((h.env_.data_root / "payloads" / id / "RobloxPlayer.app").string()),
              std::string::npos)
        << outcome.message;
    EXPECT_EQ(h.Current()["version_name"], kOld);
}

TEST(Flow, ActivationFaultKeepsTheRunnableClient) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld, kNew});
    h.Install(kOld);
    const std::string before = ReadText(h.env_.data_root / "current.json");
    h.release_ = h.AddBuild(kNew);
    SetFaultHook([](std::string_view point) {
        return point == "atomic.rename:current.json" ? FaultAction::kFail : FaultAction::kNone;
    });
    const RunOutcome outcome = h.Run();
    SetFaultHook(nullptr);
    EXPECT_EQ(outcome.exit_code, 0);
    EXPECT_NE(outcome.message.find("kept Roblox " + std::string(kOld)), std::string::npos) << outcome.message;
    EXPECT_EQ(ReadText(h.env_.data_root / "current.json"), before);
    RobloxProduct product(h.env_);
    Store store = product.OpenStore(std::chrono::seconds(2));
    EXPECT_TRUE(product.VerifyCurrent(store));
}

TEST(Flow, ReusedPublishedTreeIsHashedOnce) {
    Harness h;
    REQUIRE_FIXTURE(h);
    h.Catalog({kOld, kNew});
    h.Install(kOld);
    h.release_ = h.AddBuild(kNew);
    const RunOutcome outcome = h.Run();
    ASSERT_EQ(outcome.exit_code, 0) << outcome.message;
    EXPECT_EQ(h.Current()["version_name"], kNew);
    EXPECT_EQ(h.downloads_, 1);
}

}  // namespace
}  // namespace nightcap::update
