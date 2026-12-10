// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <map>

#include "update/roblox/canary.h"
#include "update/roblox/provider.h"
#include "update/roblox/unpack.h"
#include "update/core/state_file.h"
#include "update/test_support.h"

namespace nightcap::update {
namespace {

using testing::BuildPayload;
using testing::ClientVersion;
using testing::ManifestFor;
using testing::ReadText;
using testing::TempDir;
using testing::WriteText;
using testing::WriteZip;

class RobloxTest : public ::testing::Test {
protected:
    void TearDown() override {
        SetFaultHook(nullptr);
        SetFreeSpaceFunction(nullptr);
        ResetCrashed();
    }
};

TEST_F(RobloxTest, PlistStringReadsKeys) {
    const std::string plist = testing::InfoPlist("0.1.2.3");
    EXPECT_EQ(*PlistString(plist, "CFBundleShortVersionString"), "0.1.2.3");
    EXPECT_EQ(*PlistString(plist, "CFBundleExecutable"), "RobloxPlayer");
    EXPECT_FALSE(PlistString(plist, "Missing"));
}

class UnpackTest : public RobloxTest {
protected:
    void SetUp() override {
        executable_ = testing::FixtureExecutable();
        if (!executable_) GTEST_SKIP() << "the Mach-O fixture is not built";
        uuid_ = testing::FixtureUuid(*executable_);
    }

    UnpackRequest Request(const Path& zip, const std::string& version = "0.746.0.1") {
        UnpackRequest request;
        request.archive = zip;
        request.target_dir = dir_ / "target";
        request.expected_version_name = version;
        request.client_version = ClientVersion('a');
        std::filesystem::create_directories(request.target_dir);
        return request;
    }

    TempDir dir_;
    std::optional<std::string> executable_;
    std::string uuid_;
};

TEST_F(UnpackTest, SuccessWritesExactMetadataAndModes) {
    WriteZip(dir_ / "c.zip", testing::ClientItems("0.746.0.1", *executable_));
    auto metadata = UnpackClientArchive(Request(dir_ / "c.zip"));
    ASSERT_TRUE(metadata) << metadata.error().message;
    EXPECT_EQ(metadata->macho_uuid, uuid_);
    const auto json = nlohmann::json::parse(ReadText(dir_ / "target" / "roblox_payload.json"));
    std::vector<std::string> keys;
    for (const auto& [key, value] : json.items()) keys.push_back(key);
    EXPECT_EQ(keys, (std::vector<std::string>{
                        "app", "client", "client_version", "compatibility_status", "imported_at", "macho_uuid",
                        "schema_version", "sha256", "source", "version_name"}));
    EXPECT_EQ(json["source"], "roblox");
    EXPECT_EQ(json["compatibility_status"], "verified-candidate");
    EXPECT_EQ(json["app"]["file_count"], 3);
    const std::string plist = ReadText(dir_ / "target" / "RobloxPlayer.app" / "Contents" / "Info.plist");
    const std::size_t controller_key = plist.find("<key>GCSupportsControllerUserInteraction</key>");
    ASSERT_NE(controller_key, std::string::npos);
    EXPECT_NE(plist.find("<true/>", controller_key), std::string::npos);
    auto digest = HashTree(dir_ / "target" / "RobloxPlayer.app");
    ASSERT_TRUE(digest);
    EXPECT_EQ(json["app"]["sha256_tree"], digest->sha256_tree);
    EXPECT_EQ(json["sha256"]["executable"], *digest->FindFile("Contents/MacOS/RobloxPlayer"));
    for (std::filesystem::recursive_directory_iterator it(dir_ / "target"), end; it != end; ++it) {
        struct stat info{};
        ASSERT_EQ(stat(it->path().c_str(), &info), 0);
        EXPECT_EQ(info.st_mode & 0777, it->is_directory() ? 0555u : 0444u) << it->path();
    }
    EXPECT_TRUE(ReadPayloadMetadata(dir_ / "target"));
}

TEST_F(UnpackTest, RejectsWrongTopLevelDirectory) {
    WriteZip(dir_ / "c.zip", testing::ClientItems("0.746.0.1", *executable_, "Other.app"));
    auto metadata = UnpackClientArchive(Request(dir_ / "c.zip"));
    ASSERT_FALSE(metadata);
    EXPECT_NE(metadata.error().message.find("outside RobloxPlayer.app"), std::string::npos);
}

TEST_F(UnpackTest, RejectsWrongVersionAndBadExecutable) {
    WriteZip(dir_ / "c.zip", testing::ClientItems("0.745.0.1", *executable_));
    auto wrong_version = UnpackClientArchive(Request(dir_ / "c.zip"));
    ASSERT_FALSE(wrong_version);
    EXPECT_EQ(wrong_version.error().message, "downloaded Roblox is not version 0.746.0.1");
    std::filesystem::remove_all(dir_ / "target");
    WriteZip(dir_ / "d.zip", testing::ClientItems("0.746.0.1", "this is not a Mach-O image"));
    auto not_macho = UnpackClientArchive(Request(dir_ / "d.zip"));
    ASSERT_FALSE(not_macho);
    EXPECT_NE(not_macho.error().message.find("Mach-O"), std::string::npos);
#ifdef NIGHTCAP_MACHO_FIXTURE_DIR
    const Path dylib = Path(NIGHTCAP_MACHO_FIXTURE_DIR) / "libfixture.dylib";
    if (std::filesystem::exists(dylib)) {
        std::filesystem::remove_all(dir_ / "target");
        WriteZip(dir_ / "e.zip", testing::ClientItems("0.746.0.1", ReadText(dylib)));
        auto library = UnpackClientArchive(Request(dir_ / "e.zip"));
        ASSERT_FALSE(library);
        EXPECT_NE(library.error().message.find("Mach-O"), std::string::npos);
    }
#endif
}

TEST_F(UnpackTest, ListedBuildWithWrongUuidIsRejected) {
    WriteZip(dir_ / "c.zip", testing::ClientItems("0.746.0.1", *executable_));
    UnpackRequest request = Request(dir_ / "c.zip");
    request.expected_uuid = std::string(32, '0');
    request.listed = true;
    auto metadata = UnpackClientArchive(request);
    ASSERT_FALSE(metadata);
    EXPECT_EQ(metadata.error().message, "downloaded Roblox build is not the catalog's build");
}

TEST_F(UnpackTest, SymlinkEntriesAreRefused) {
    auto items = testing::ClientItems("0.746.0.1", *executable_);
    items.push_back({"RobloxPlayer.app/Contents/link", "target", true, false});
    WriteZip(dir_ / "c.zip", items);
    EXPECT_FALSE(UnpackClientArchive(Request(dir_ / "c.zip")));
}

TEST_F(UnpackTest, RefusesUpFrontWithoutDiskSpace) {
    WriteZip(dir_ / "c.zip", testing::ClientItems("0.746.0.1", *executable_));
    SetFreeSpaceFunction([](const Path&) { return std::optional<std::uint64_t>(1024); });
    auto metadata = UnpackClientArchive(Request(dir_ / "c.zip"));
    ASSERT_FALSE(metadata);
    EXPECT_NE(metadata.error().message.find("not enough free space in " + (dir_ / "target").string()),
              std::string::npos);
    EXPECT_NE(metadata.error().message.find("MiB"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(dir_ / "target" / "RobloxPlayer.app"));
}

class GoldenStoreTest : public RobloxTest {
protected:
    void SetUp() override {
        env_.data_root = dir_ / "data";
        env_.cache_root = dir_ / "cache";
        env_.state_root = dir_ / "state";
        env_.config_file = dir_ / "config.yaml";
        env_.catalog_path = dir_ / "catalog.json";
        env_.system_root = dir_ / "system";
        env_.canary_launcher = dir_ / "nightcap";
        env_.runtime_binary = dir_ / "nightcap";
        std::filesystem::create_directories(env_.data_root);
        listed_ = BuildPayload(env_.data_root, "0.746.0.1", 'a', std::string(32, 'a'), "listed-binary");
        unlisted_ = BuildPayload(env_.data_root, "0.747.0.1", 'b', std::string(32, 'b'), "unlisted-binary");
        testing::WriteCatalog(env_.catalog_path, {{"0.746.0.1", ClientVersion('a'), std::string(32, 'a'),
                                                   listed_.metadata.executable_sha256}});
        WriteApprovals();
    }

    Path ReceiptPath() const { return env_.data_root / approval_path_; }

    std::string Fingerprint(const PayloadMetadata& meta) {
        return Sha256Hex("payload_id=" + meta.payload_id() +
                         "\nmetadata=" + Sha256Hex(ReadText(unlisted_.directory / "roblox_payload.json")) +
                         "\nexecutable=" + meta.executable_sha256 + "\napp=" + meta.tree_sha256 + "\n");
    }

    void WriteApprovals() {
        const std::string id = unlisted_.metadata.payload_id();
        const std::string fingerprint = Fingerprint(unlisted_.metadata);
        build_id_ = std::string(40, 'c');
        runtime_sha_ = std::string(64, 'd');
        std::string attestation_hashes[2];
        std::string attestation_bytes[2];
        for (int run = 1; run <= 2; ++run) {
            nlohmann::json attestation = {
                {"schema_version", 1},
                {"status", "passed"},
                {"canary_tier", "C"},
                {"run", run},
                {"run_id", id + "-" + std::to_string(run) + "-1700000000-42"},
                {"payload_id", id},
                {"payload_fingerprint", fingerprint},
                {"runtime_sha256", runtime_sha_},
                {"runtime_build_id", build_id_},
                {"readiness_log_sha256", std::string(64, 'e')}};
            attestation_bytes[run - 1] = attestation.dump(2) + "\n";
            attestation_hashes[run - 1] = Sha256Hex(attestation_bytes[run - 1]);
        }
        generation_ = Sha256Hex("runtime_build_id=" + build_id_ + "\npayload=" + fingerprint +
                                "\ncanary_1=" + attestation_hashes[0] + "\ncanary_2=" + attestation_hashes[1] + "\n")
                          .substr(0, 40);
        const std::string stem = id + "-" + generation_;
        approval_path_ = "approvals/" + stem + ".json";
        receipt_ = {
            {"schema_version", 1},
            {"status", "approved"},
            {"payload_id", id},
            {"generation", generation_},
            {"payload_path",
             "/Users/user/.local/share/nightcap/payloads/" + id + "/RobloxPlayer.app/Contents/MacOS/RobloxPlayer"},
            {"macho_uuid", unlisted_.metadata.macho_uuid},
            {"payload_sha256", unlisted_.metadata.executable_sha256},
            {"payload_fingerprint", fingerprint},
            {"canary_runtime_sha256", runtime_sha_},
            {"runtime_sha256", runtime_sha_},
            {"runtime_build_id", build_id_},
            {"canary_tier", "C"},
            {"successful_runs", 2},
            {"canary_attestation_sha256", {attestation_hashes[0], attestation_hashes[1]}},
            {"approved_at", "2026-01-01T00:00:00Z"}};
        WriteText(env_.data_root / "approvals" / (stem + ".canary-1.json"), attestation_bytes[0], 0444);
        WriteText(env_.data_root / "approvals" / (stem + ".canary-2.json"), attestation_bytes[1], 0444);
        WriteReceipt(receipt_);
        WriteText(env_.data_root / "current.json", DumpJson(ManifestFor(unlisted_.metadata, approval_path_, 200)));
        WriteText(env_.data_root / "previous_good.json", DumpJson(ManifestFor(listed_.metadata, "", 100)));
    }

    void WriteReceipt(const nlohmann::json& receipt) { WriteText(ReceiptPath(), receipt.dump(2) + "\n", 0444); }

    TempDir dir_;
    RobloxEnvironment env_;
    testing::BuiltPayload listed_;
    testing::BuiltPayload unlisted_;
    nlohmann::json receipt_;
    std::string approval_path_;
    std::string generation_;
    std::string build_id_;
    std::string runtime_sha_;
};

TEST_F(GoldenStoreTest, VerifyCurrentAcceptsTheApprovedUnlistedBuild) {
    RobloxProduct product(env_);
    Store store = product.OpenStore(std::chrono::seconds(2));
    auto current = product.VerifyCurrent(store);
    ASSERT_TRUE(current) << current.error().message;
    EXPECT_EQ(current->payload_id, unlisted_.metadata.payload_id());
}

TEST_F(GoldenStoreTest, StatusPrintsAllThreeDocuments) {
    RobloxProduct product(env_);
    Store store = product.OpenStore(std::chrono::seconds(2));
    WriteText(env_.data_root / "update.json", R"({"phase":"current"})", 0600);
    auto status = product.Status(store);
    ASSERT_TRUE(status) << status.error().message;
    EXPECT_EQ((*status)["updates"]["phase"], "current");
    EXPECT_EQ((*status)["current"]["payload_id"], unlisted_.metadata.payload_id());
    EXPECT_EQ((*status)["previous_good"]["payload_id"], listed_.metadata.payload_id());
}

TEST_F(GoldenStoreTest, StatusOnAnEmptyStoreIsAllNull) {
    RobloxProduct product(env_);
    std::filesystem::remove(env_.data_root / "current.json");
    std::filesystem::remove(env_.data_root / "previous_good.json");
    Store store = product.OpenStore(std::chrono::seconds(2));
    auto status = product.Status(store);
    ASSERT_TRUE(status);
    EXPECT_TRUE((*status)["current"].is_null());
    EXPECT_TRUE((*status)["previous_good"].is_null());
    EXPECT_TRUE((*status)["updates"].is_null());
}

TEST_F(GoldenStoreTest, RollbackRestoresTheListedBuildAndHoldsBackTheOther) {
    RobloxProduct product(env_);
    Store store = product.OpenStore(std::chrono::seconds(2));
    const std::string previous_bytes = ReadText(env_.data_root / "previous_good.json");
    auto restored = product.Rollback(store);
    ASSERT_TRUE(restored) << restored.error().message;
    EXPECT_EQ(restored->payload_id, listed_.metadata.payload_id());
    EXPECT_EQ(ReadText(env_.data_root / "current.json"), previous_bytes);
    EXPECT_EQ(ReadText(env_.data_root / "previous_good.json"), previous_bytes);
    const auto state = LoadStateOrEmpty(env_.data_root / "update.json");
    EXPECT_EQ(state["held_back"]["payload_id"], unlisted_.metadata.payload_id());
    EXPECT_EQ(state["held_back"]["version_name"], "0.747.0.1");
}

TEST_F(GoldenStoreTest, RollbackWithoutPreviousGoodFails) {
    RobloxProduct product(env_);
    std::filesystem::remove(env_.data_root / "previous_good.json");
    Store store = product.OpenStore(std::chrono::seconds(2));
    auto restored = product.Rollback(store);
    ASSERT_FALSE(restored);
    EXPECT_EQ(restored.error().message, "no previous-good payload");
}

TEST_F(GoldenStoreTest, EachCorruptedReceiptFieldIsNamed) {
    RobloxProduct product(env_);
    Store store = product.OpenStore(std::chrono::seconds(2));
    const std::map<std::string, nlohmann::json> corruptions = {
        {"schema_version", 2},
        {"status", "pending"},
        {"payload_id", "version-0000000000000000-" + std::string(32, '0')},
        {"generation", std::string(40, '0')},
        {"payload_path", "/elsewhere/RobloxPlayer"},
        {"macho_uuid", std::string(32, '9')},
        {"payload_sha256", std::string(64, '9')},
        {"payload_fingerprint", std::string(64, '9')},
        {"canary_runtime_sha256", std::string(64, '9')},
        {"runtime_sha256", std::string(64, '9')},
        {"runtime_build_id", std::string(40, '9')},
        {"canary_tier", "B"},
        {"successful_runs", 1},
        {"canary_attestation_sha256", nlohmann::json::array({std::string(64, '9'), std::string(64, '8')})},
    };
    for (const auto& [key, value] : corruptions) {
        nlohmann::json broken = receipt_;
        broken[key] = value;
        WriteReceipt(broken);
        auto current = product.VerifyCurrent(store);
        ASSERT_FALSE(current) << key;
        EXPECT_NE(current.error().message.find(key), std::string::npos) << key << ": " << current.error().message;
    }
    WriteReceipt(receipt_);
    EXPECT_TRUE(product.VerifyCurrent(store));
}

TEST_F(GoldenStoreTest, WritableOrTamperedApprovalFilesFail) {
    RobloxProduct product(env_);
    Store store = product.OpenStore(std::chrono::seconds(2));
    chmod(ReceiptPath().c_str(), 0644);
    auto writable = product.VerifyCurrent(store);
    ASSERT_FALSE(writable);
    EXPECT_NE(writable.error().message.find("writable"), std::string::npos);
    chmod(ReceiptPath().c_str(), 0444);
    ASSERT_TRUE(product.VerifyCurrent(store));
    const Path attestation =
        Path(ReceiptPath().string().substr(0, ReceiptPath().string().size() - 5) + ".canary-1.json");
    const std::string original = ReadText(attestation);
    WriteText(attestation, original + " ", 0444);
    auto tampered = product.VerifyCurrent(store);
    ASSERT_FALSE(tampered);
    EXPECT_NE(tampered.error().message.find("canary-1"), std::string::npos);
    WriteText(attestation, original, 0444);
    EXPECT_TRUE(product.VerifyCurrent(store));
}

TEST_F(GoldenStoreTest, MissingApprovalReferenceOnUnlistedBuildFails) {
    RobloxProduct product(env_);
    WriteText(env_.data_root / "current.json", DumpJson(ManifestFor(unlisted_.metadata, "", 200)));
    Store store = product.OpenStore(std::chrono::seconds(2));
    auto current = product.VerifyCurrent(store);
    ASSERT_FALSE(current);
    EXPECT_NE(current.error().message.find("no approval"), std::string::npos);
}

TEST_F(GoldenStoreTest, CorruptedExecutableIsRefused) {
    RobloxProduct product(env_);
    Store store = product.OpenStore(std::chrono::seconds(2));
    const Path executable = ExecutablePath(unlisted_.directory);
    chmod(unlisted_.directory.c_str(), 0755);
    chmod((unlisted_.directory / "RobloxPlayer.app" / "Contents" / "MacOS").c_str(), 0755);
    WriteText(executable, "unlisted-binarY", 0444);
    auto current = product.VerifyCurrent(store);
    ASSERT_FALSE(current);
    EXPECT_NE(current.error().message.find(executable.string()), std::string::npos) << current.error().message;
}

TEST_F(GoldenStoreTest, MissingPayloadSha256IsBackfilled) {
    RobloxProduct product(env_);
    nlohmann::json manifest = ManifestFor(listed_.metadata, "", 100);
    manifest.erase("payload_sha256");
    WriteText(env_.data_root / "current.json", DumpJson(manifest));
    Store store = product.OpenStore(std::chrono::seconds(2));
    ASSERT_TRUE(product.VerifyCurrent(store));
    const auto rewritten = nlohmann::json::parse(ReadText(env_.data_root / "current.json"));
    EXPECT_EQ(rewritten["payload_sha256"], listed_.metadata.executable_sha256);
}

TEST_F(GoldenStoreTest, WrittenApprovalsValidate) {
    RuntimeIdentity runtime{std::string(64, 'a'), std::string(40, 'b')};
    ApprovalInput input;
    input.metadata = unlisted_.metadata;
    input.metadata.file_sha256 = Sha256Hex(ReadText(unlisted_.directory / "roblox_payload.json"));
    input.canonical_executable = ExecutablePath(unlisted_.directory).string();
    input.runtime = runtime;
    input.log_sha256 = {std::string(64, '1'), std::string(64, '2')};
    input.epoch = 1700000000;
    auto path = WriteApproval(env_.data_root, input);
    ASSERT_TRUE(path) << path.error().message;
    EXPECT_TRUE(IsApprovalPathShape(*path, unlisted_.metadata.payload_id()));
    auto valid = ValidateApproval(env_.data_root, *path, input.metadata, input.canonical_executable);
    EXPECT_TRUE(valid) << valid.error().message;
    auto again = WriteApproval(env_.data_root, input);
    ASSERT_TRUE(again);
    EXPECT_EQ(*again, *path);
    struct stat info{};
    ASSERT_EQ(stat((env_.data_root / *path).c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0444u);
}

struct CanaryCase {
    std::string name;
    std::string log;
    bool signaled = false;
    int code = 0;
    CanaryKind expected = CanaryKind::kPass;
    std::string reason_contains;
};

std::string GoodLog(int swap = 20, bool with_signal_after = false) {
    std::string log =
        "[nightcap] patch 'inert crash reporter' applied\n[FLog::UpdateController] Updater not found. Skipping update\n"
        "[nightcap] every client pattern found\n"
        "[window] first Roblox frame presented\n[window] SwapBuffers #1\n[window] SwapBuffers #" +
        std::to_string(swap) + "\n[window] automatic exit requested\n";
    if (with_signal_after) log += "nightcap: signal 11 (Segmentation fault)\n";
    return log;
}

std::string Without(std::string log, const std::string& marker) {
    const std::size_t at = log.find(marker);
    if (at != std::string::npos) log.erase(at, marker.size());
    return log;
}

TEST_F(RobloxTest, ReadinessLogTable) {
    const std::vector<CanaryCase> cases = {
        {"pass", GoodLog(), false, 0, CanaryKind::kPass, ""},
        {"swap 19", GoodLog(19), false, 0, CanaryKind::kFail, "SwapBuffers"},
        {"swap 20", GoodLog(20), false, 0, CanaryKind::kPass, ""},
        {"swap 60", GoodLog(60), false, 0, CanaryKind::kPass, ""},
        {"no crash reporter", Without(GoodLog(), "[nightcap] patch 'inert crash reporter' applied"), false, 0,
         CanaryKind::kFail, "readiness marker is missing: [nightcap] patch 'inert crash reporter' applied"},
        {"no self update", Without(GoodLog(), "[FLog::UpdateController] Updater not found. Skipping update"), false, 0,
         CanaryKind::kFail, "readiness marker is missing: [FLog::UpdateController] Updater not found. Skipping update"},
        {"no pattern check", Without(GoodLog(), "[nightcap] every client pattern found"), false, 0, CanaryKind::kFail,
         "readiness marker is missing: [nightcap] every client pattern found"},
        {"patterns missing",
         Without(GoodLog(), "[nightcap] every client pattern found") +
             "[nightcap] client patterns missing: render scale, custom sky\n",
         false, 0, CanaryKind::kFail, "don't find their code in this Roblox: render scale, custom sky"},
        {"no first frame", Without(GoodLog(), "[window] first Roblox frame presented"), false, 0, CanaryKind::kFail,
         "readiness marker is missing: [window] first Roblox frame presented"},
        {"no exit request", Without(GoodLog(), "[window] automatic exit requested"), false, 0, CanaryKind::kFail,
         "readiness marker is missing: [window] automatic exit requested"},
        {"signal with clean exit", GoodLog(20, true), false, 0, CanaryKind::kFail, "signal"},
        {"teardown segfault by signal", GoodLog(20, true), true, 11, CanaryKind::kPass, ""},
        {"teardown segfault by status", GoodLog(20, true), false, 139, CanaryKind::kPass, ""},
        {"segfault before exit request",
         "[nightcap] patch 'inert crash reporter' applied\n[FLog::UpdateController] Updater not found. Skipping "
         "update\n"
         "[window] first Roblox frame presented\n[window] SwapBuffers #20\nnightcap: signal 11 (x)\n"
         "[window] automatic exit requested\n",
         true, 11, CanaryKind::kFail, "exited with status 139"},
        {"segfault without markers", "nightcap: signal 11\n", true, 11, CanaryKind::kFail, "exited with status 139"},
        {"plain failure", GoodLog(), false, 3, CanaryKind::kFail, "the test launch exited with status 3"},
        {"other signal", GoodLog(), true, 9, CanaryKind::kFail, "exited with status 137"},
    };
    for (const CanaryCase& test : cases) {
        TempDir dir;
        CanaryConfig config;
        config.launcher = dir / "nightcap";
        config.system_root = dir / "sys";
        config.cache_root = dir / "cache";
        config.state_root = dir / "state";
        config.environment = [](std::string_view) { return std::optional<std::string>(); };
        config.runner = [&](const CanarySpawn& spawn) {
            std::ofstream(spawn.log_path, std::ios::app) << test.log;
            CanaryRunResult result;
            result.signaled = test.signaled;
            result.code = test.code;
            return result;
        };
        const CanaryOutcome outcome = RunReadinessLaunch(config, dir / "exe");
        EXPECT_EQ(outcome.kind, test.expected) << test.name << ": " << outcome.reason;
        EXPECT_NE(outcome.reason.find(test.reason_contains), std::string::npos) << test.name << ": " << outcome.reason;
        EXPECT_FALSE(outcome.log_sha256.empty()) << test.name;
    }
}

TEST_F(RobloxTest, ReadinessSpawnFailuresAndTimeouts) {
    TempDir dir;
    CanaryConfig config;
    config.launcher = dir / "nightcap";
    config.cache_root = dir / "cache";
    config.state_root = dir / "state";
    config.environment = [](std::string_view) { return std::optional<std::string>(); };
    config.runner = [](const CanarySpawn&) {
        CanaryRunResult result;
        result.spawn_error = EAGAIN;
        return result;
    };
    EXPECT_EQ(RunReadinessLaunch(config, dir / "exe").kind, CanaryKind::kRetryLater);
    config.runner = [](const CanarySpawn&) {
        CanaryRunResult result;
        result.spawn_error = ENOENT;
        return result;
    };
    EXPECT_EQ(RunReadinessLaunch(config, dir / "exe").kind, CanaryKind::kFail);
    config.runner = [](const CanarySpawn&) {
        CanaryRunResult result;
        result.timed_out = true;
        return result;
    };
    const CanaryOutcome timed_out = RunReadinessLaunch(config, dir / "exe");
    EXPECT_EQ(timed_out.kind, CanaryKind::kFail);
    EXPECT_EQ(timed_out.reason, "the test launch timed out");
}

TEST_F(RobloxTest, ReadinessEnvironmentIsExact) {
    TempDir dir;
    const std::map<std::string, std::string> parent = {
        {"DISPLAY", ":0"},
        {"WAYLAND_DISPLAY", "wayland-1"},
        {"SECRET_TEST_VAR", "leak"},
        {"HOME", "/home/real"},
        {"NIGHTCAP_METAL", "0"},
        {"https_proxy", "http://proxy:1"},
        {"XDG_DATA_HOME", "/real"},
        {"PATH", "/opt/evil"},
        {"LD_LIBRARY_PATH", "/opt/lib"},
    };
    CanaryConfig config;
    config.launcher = dir / "nightcap";
    config.system_root = dir / "sys";
    config.cache_root = dir / "cache";
    config.state_root = dir / "state";
    config.environment = [&](std::string_view name) {
        const auto it = parent.find(std::string(name));
        return it == parent.end() ? std::optional<std::string>() : std::optional<std::string>(it->second);
    };
    CanarySpawn seen;
    config.runner = [&](const CanarySpawn& spawn) {
        seen = spawn;
        std::ofstream(spawn.log_path, std::ios::app) << GoodLog();
        return CanaryRunResult{};
    };
    EXPECT_EQ(RunReadinessLaunch(config, dir / "payload" / "exe").kind, CanaryKind::kPass);
    std::map<std::string, std::string> environment;
    for (const std::string& entry : seen.environment) {
        const std::size_t equals = entry.find('=');
        ASSERT_NE(equals, std::string::npos);
        ASSERT_TRUE(environment.emplace(entry.substr(0, equals), entry.substr(equals + 1)).second) << entry;
    }
    EXPECT_EQ(environment.count("SECRET_TEST_VAR"), 0u);
    EXPECT_EQ(environment["DISPLAY"], ":0");
    EXPECT_EQ(environment["WAYLAND_DISPLAY"], "wayland-1");
    EXPECT_EQ(environment["NIGHTCAP_METAL"], "0");
    EXPECT_EQ(environment["https_proxy"], "http://proxy:1");
    EXPECT_EQ(environment["LD_LIBRARY_PATH"], "/opt/lib");
    EXPECT_EQ(environment["PATH"], "/usr/bin:/bin");
    EXPECT_NE(environment["HOME"], "/home/real");
    EXPECT_NE(environment["XDG_DATA_HOME"], "/real");
    EXPECT_EQ(environment["NIGHTCAP_ISOLATED_CANARY"], "1");
    EXPECT_EQ(environment["NIGHTCAP_IGNORE_WINDOW_CLOSE"], "1");
    EXPECT_EQ(environment["NIGHTCAP_WINDOW_TRACE"], "1");
    EXPECT_EQ(environment["NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS"], "5000");
    EXPECT_EQ(environment["NIGHTCAP_DATA_ROOT"], environment["XDG_DATA_HOME"]);
    EXPECT_EQ(environment.size(), 5u + 14u);
    EXPECT_EQ(seen.argv, (std::vector<std::string>{
                             (dir / "nightcap").string(), "--continue", "--system-root", (dir / "sys").string(),
                             (dir / "payload" / "exe").string()}));
    EXPECT_EQ(seen.log_path.parent_path(), dir / "state" / "logs" / "update-canary");
    struct stat info{};
    ASSERT_EQ(stat(seen.log_path.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600u);
    for (std::filesystem::directory_iterator it(dir / "cache" / "update"), end; it != end; ++it) {
        EXPECT_NE(it->path().filename().string().rfind("canary-", 0), 0u) << "isolated directory left behind";
    }
}

TEST_F(RobloxTest, CanaryLogsArePruned) {
    TempDir dir;
    const Path logs = CanaryLogDirectory(dir.path());
    for (int i = 0; i < 14; ++i) {
        WriteText(logs / ("launch-1-" + std::to_string(i) + ".log"), "x", 0600);
        std::filesystem::last_write_time(logs / ("launch-1-" + std::to_string(i) + ".log"),
                                         std::filesystem::file_time_type::clock::now() - std::chrono::minutes(100 - i));
    }
    PruneCanaryLogs(dir.path(), 10);
    std::size_t count = 0;
    for (std::filesystem::directory_iterator it(logs), end; it != end; ++it) ++count;
    EXPECT_EQ(count, 10u);
    EXPECT_TRUE(std::filesystem::exists(logs / "launch-1-13.log"));
    EXPECT_FALSE(std::filesystem::exists(logs / "launch-1-0.log"));
}

}  // namespace
}  // namespace nightcap::update
