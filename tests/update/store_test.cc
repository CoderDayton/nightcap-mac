// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <thread>

#include "update/io/file_lock.h"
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

class StoreTest : public ::testing::Test {
protected:
    void TearDown() override {
        SetFaultHook(nullptr);
        ResetCrashed();
    }

    Store MakeStore(const Path& root) {
        return Store(root, [](std::string_view id) { return IsRobloxPayloadId(id); }, std::chrono::seconds(2));
    }

    PayloadMetadata Meta(char digit, const std::string& version = "0.1.0.1") {
        PayloadMetadata meta;
        meta.version_name = version;
        meta.client_version = ClientVersion(digit);
        meta.macho_uuid = std::string(32, digit);
        return meta;
    }

    std::vector<std::string> Names(const Path& dir) {
        std::vector<std::string> names;
        std::error_code error;
        for (std::filesystem::directory_iterator it(dir, error), end; !error && it != end; it.increment(error)) {
            names.push_back(it->path().filename().string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    void FailPoint(const std::string& point) {
        SetFaultHook(
            [point](std::string_view name) { return name == point ? FaultAction::kFail : FaultAction::kNone; });
    }
};

TEST_F(StoreTest, TreeHashMatchesTheFormat) {
    TempDir dir;
    WriteText(dir / "t" / "a.txt", "A");
    WriteText(dir / "t" / "sub" / "b.txt", "B");
    WriteText(dir / "t" / "Z.txt", "Z");
    auto digest = HashTree(dir / "t");
    ASSERT_TRUE(digest) << digest.error().message;
    const std::string expected =
        Sha256Hex(Sha256Hex("Z") + "  Z.txt" + std::string(1, '\0') + Sha256Hex("A") + "  a.txt" +
                  std::string(1, '\0') + Sha256Hex("B") + "  sub/b.txt" + std::string(1, '\0'));
    EXPECT_EQ(digest->sha256_tree, expected);
    EXPECT_EQ(digest->file_count, 3u);
}

TEST_F(StoreTest, TreeHashRejectsSymlinks) {
    TempDir dir;
    WriteText(dir / "t" / "a.txt", "A");
    ASSERT_EQ(symlink("a.txt", (dir / "t" / "link").c_str()), 0);
    auto digest = HashTree(dir / "t");
    ASSERT_FALSE(digest);
    EXPECT_NE(digest.error().message.find("link"), std::string::npos);
}

TEST_F(StoreTest, AtomicWriteKeepsOldBytesOnEveryFault) {
    TempDir dir;
    const Path file = dir / "m.json";
    ASSERT_TRUE(WriteFileAtomic(file, "old"));
    for (const char* phase : {"create", "write", "fsync", "rename"}) {
        FailPoint(std::string("atomic.") + phase + ":m.json");
        auto written = WriteFileAtomic(file, "new");
        EXPECT_FALSE(written) << phase;
        EXPECT_EQ(ReadText(file), "old") << phase;
        EXPECT_EQ(Names(dir.path()), std::vector<std::string>{"m.json"}) << phase;
    }
    SetFaultHook(nullptr);
    ASSERT_TRUE(WriteFileAtomic(file, "new"));
    EXPECT_EQ(ReadText(file), "new");
}

TEST_F(StoreTest, FirstInstallThenSwitchKeepsExactPreviousBytes) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    const nlohmann::json first = ManifestFor(Meta('a'), "", 10);
    const nlohmann::json second = ManifestFor(Meta('b'), "", 20);
    ASSERT_TRUE(store.Activate(first, nullptr));
    EXPECT_FALSE(std::filesystem::exists(store.previous_good_path()));
    const std::string first_bytes = ReadText(store.current_path());
    ASSERT_TRUE(store.Activate(second, nullptr));
    EXPECT_EQ(ReadText(store.previous_good_path()), first_bytes);
    EXPECT_EQ(ReadText(store.current_path()), DumpJson(second));
}

TEST_F(StoreTest, SamePayloadTwiceRewritesCurrentOnly) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    ASSERT_TRUE(store.Activate(ManifestFor(Meta('a'), "", 10), nullptr));
    ASSERT_TRUE(store.Activate(ManifestFor(Meta('a'), "", 30), nullptr));
    EXPECT_FALSE(std::filesystem::exists(store.previous_good_path()));
    EXPECT_NE(ReadText(store.current_path()).find("30"), std::string::npos);
}

TEST_F(StoreTest, ActivationFaultsLeaveARunnableStore) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    ASSERT_TRUE(store.Activate(ManifestFor(Meta('a'), "", 10), nullptr));
    const std::string before = ReadText(store.current_path());
    for (const char* point :
         {"atomic.create:current.json", "atomic.write:current.json", "atomic.fsync:current.json",
          "atomic.rename:current.json", "atomic.rename:previous_good.json"}) {
        FailPoint(point);
        EXPECT_FALSE(store.Activate(ManifestFor(Meta('b'), "", 20), nullptr)) << point;
        EXPECT_EQ(ReadText(store.current_path()), before) << point;
        EXPECT_FALSE(std::filesystem::exists(store.previous_good_path())) << point;
        EXPECT_EQ(Names(dir.path()), (std::vector<std::string>{".payload-store.lock", "current.json"})) << point;
    }
}

TEST_F(StoreTest, FailedSwitchRestoresAnOlderPreviousGood) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    ASSERT_TRUE(store.Activate(ManifestFor(Meta('a'), "", 10), nullptr));
    ASSERT_TRUE(store.Activate(ManifestFor(Meta('b'), "", 20), nullptr));
    const std::string previous = ReadText(store.previous_good_path());
    const std::string current = ReadText(store.current_path());
    FailPoint("atomic.rename:current.json");
    EXPECT_FALSE(store.Activate(ManifestFor(Meta('c'), "", 30), nullptr));
    EXPECT_EQ(ReadText(store.previous_good_path()), previous);
    EXPECT_EQ(ReadText(store.current_path()), current);
}

TEST_F(StoreTest, VerifyFailureRefusesActivation) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    auto refused = store.Activate(ManifestFor(Meta('a')), [] { return fail("tree is corrupt: /x/y"); });
    ASSERT_FALSE(refused);
    EXPECT_NE(refused.error().message.find("/x/y"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(store.current_path()));
}

TEST_F(StoreTest, InvalidCurrentManifestIsAnErrorNotMissing) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    WriteText(store.current_path(), "{ not json");
    auto read = store.ReadManifest(store.current_path());
    ASSERT_FALSE(read);
    EXPECT_NE(read.error().message.find("current.json"), std::string::npos);
    EXPECT_FALSE(store.Activate(ManifestFor(Meta('a')), nullptr));
    EXPECT_EQ(ReadText(store.current_path()), "{ not json");
}

TEST_F(StoreTest, PublishQuarantinesDifferentExistingTree) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    const auto built = BuildPayload(dir.path(), "0.1.0.1", 'a', std::string(32, 'a'), "old-binary");
    auto stage = store.CreateStage("version-aaaaaaaaaaaaaaaa");
    ASSERT_TRUE(stage);
    WriteText(*stage / "marker.txt", "new tree");
    auto outcome = store.Publish(*stage, built.metadata.payload_id(), [](const Path&) { return false; });
    ASSERT_TRUE(outcome) << outcome.error().message;
    EXPECT_TRUE(outcome->quarantined_existing);
    EXPECT_EQ(ReadText(store.payload_dir(built.metadata.payload_id()) / "marker.txt"), "new tree");
    const auto quarantined = Names(store.quarantine_dir());
    ASSERT_EQ(quarantined.size(), 1u);
    EXPECT_EQ(quarantined[0].rfind(built.metadata.payload_id() + "-", 0), 0u);
}

TEST_F(StoreTest, PublishReusesAMatchingExistingTree) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    const auto built = BuildPayload(dir.path(), "0.1.0.1", 'a', std::string(32, 'a'));
    auto stage = store.CreateStage("x");
    ASSERT_TRUE(stage);
    WriteText(*stage / "f", "x");
    auto outcome = store.Publish(*stage, built.metadata.payload_id(), [](const Path&) { return true; });
    ASSERT_TRUE(outcome);
    EXPECT_TRUE(outcome->reused_existing);
    EXPECT_FALSE(std::filesystem::exists(*stage));
    EXPECT_FALSE(std::filesystem::exists(store.quarantine_dir()));
}

TEST_F(StoreTest, CleanStartRemovesStagesAndTempManifests) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    const auto built = BuildPayload(dir.path(), "0.1.0.1", 'a', std::string(32, 'a'));
    WriteText(dir / "payloads" / ".stage-version-x-1-1" / "RobloxPlayer.app" / "f", "partial");
    WriteText(dir / ".manifest-1-2", "{}");
    WriteText(dir / "current.json.keep", "unrelated");
    auto cleanup = store.RemoveStaleStages();
    ASSERT_TRUE(cleanup) << cleanup.error().message;
    EXPECT_EQ(cleanup->count, 2u);
    EXPECT_EQ(Names(dir / "payloads"), std::vector<std::string>{built.metadata.payload_id()});
    EXPECT_TRUE(std::filesystem::exists(dir / "current.json.keep"));
}

TEST_F(StoreTest, GcKeepsProtectedAndCapsTheRest) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    std::vector<std::string> ids;
    for (const char digit : {'a', 'b', 'c', 'd', 'e', 'f'}) {
        ids.push_back(BuildPayload(dir.path(), "0.1.0." + std::string(1, digit), digit, std::string(32, digit))
                          .metadata.payload_id());
    }
    WriteText(dir / "payloads" / ".stage-old-1-1" / "x", "x");
    WriteText(dir / "quarantine" / "junk" / "x", "x");
    WriteText(dir / "payloads" / "not-a-payload" / "x", "x");
    GcPlan plan;
    plan.keep_always = {ids[0], ids[1]};
    plan.keep_if_room = {ids[2], ids[3], ids[4]};
    auto report = store.CollectGarbage(plan);
    ASSERT_TRUE(report) << report.error().message;
    const auto remaining = Names(dir / "payloads");
    EXPECT_TRUE(std::find(remaining.begin(), remaining.end(), ids[0]) != remaining.end());
    EXPECT_TRUE(std::find(remaining.begin(), remaining.end(), ids[1]) != remaining.end());
    EXPECT_TRUE(std::find(remaining.begin(), remaining.end(), ids[5]) == remaining.end());
    EXPECT_TRUE(std::find(remaining.begin(), remaining.end(), "not-a-payload") != remaining.end());
    EXPECT_EQ(
        std::count_if(remaining.begin(), remaining.end(), [](const std::string& n) { return IsRobloxPayloadId(n); }),
        4);
    EXPECT_EQ(report->removed_payloads, 2u);
    EXPECT_GT(report->freed_bytes, 0u);
    EXPECT_TRUE(Names(dir / "quarantine").empty());
}

TEST_F(StoreTest, ResolvesInterruptedPromotionFromRecoveryFile) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    const std::string good = DumpJson(ManifestFor(Meta('a'), "", 5));
    const std::string current = DumpJson(ManifestFor(Meta('b'), "", 6));
    WriteText(store.current_path(), current);
    WriteText(store.previous_good_path(), current);
    WriteText(dir / ".previous_good-recovery.json", good);
    ASSERT_TRUE(store.ResolveInterruptedPromotion());
    EXPECT_EQ(ReadText(store.previous_good_path()), good);
    EXPECT_FALSE(std::filesystem::exists(dir / ".previous_good-recovery.json"));
}

TEST_F(StoreTest, ResolvesInterruptedPromotionWithAbsentMarker) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    const std::string current = DumpJson(ManifestFor(Meta('b'), "", 6));
    WriteText(store.current_path(), current);
    WriteText(store.previous_good_path(), current);
    WriteText(dir / ".previous_good-recovery.absent", "");
    ASSERT_TRUE(store.ResolveInterruptedPromotion());
    EXPECT_FALSE(std::filesystem::exists(store.previous_good_path()));
    EXPECT_FALSE(std::filesystem::exists(dir / ".previous_good-recovery.absent"));
}

TEST_F(StoreTest, StaleRecoveryFileIsJustDeleted) {
    TempDir dir;
    Store store = MakeStore(dir.path());
    const std::string older = DumpJson(ManifestFor(Meta('a'), "", 5));
    WriteText(store.current_path(), DumpJson(ManifestFor(Meta('b'), "", 6)));
    WriteText(store.previous_good_path(), older);
    WriteText(dir / ".previous_good-recovery.json", "{}");
    ASSERT_TRUE(store.ResolveInterruptedPromotion());
    EXPECT_EQ(ReadText(store.previous_good_path()), older);
    EXPECT_FALSE(std::filesystem::exists(dir / ".previous_good-recovery.json"));
}

TEST_F(StoreTest, LockExcludesAndRecordsPid) {
    TempDir dir;
    const Path file = dir / ".lock";
    auto first = AcquireFileLock(file, std::chrono::milliseconds(0));
    ASSERT_TRUE(first);
    ASSERT_TRUE(*first);
    EXPECT_EQ(ReadText(file), std::to_string(getpid()) + "\n");
    auto busy = AcquireFileLock(file, std::chrono::milliseconds(0));
    ASSERT_TRUE(busy);
    EXPECT_FALSE(*busy);
    int announced = 0;
    auto timed_out = AcquireFileLock(file, std::chrono::milliseconds(300), [&] { ++announced; });
    ASSERT_FALSE(timed_out);
    EXPECT_NE(timed_out.error().message.find(std::to_string(getpid())), std::string::npos);
    EXPECT_NE(timed_out.error().message.find(".lock"), std::string::npos);
    EXPECT_EQ(announced, 1);
}

TEST_F(StoreTest, WaiterAcquiresAfterRelease) {
    TempDir dir;
    const Path file = dir / ".lock";
    auto held = AcquireFileLock(file, std::chrono::milliseconds(0));
    ASSERT_TRUE(held && *held);
    std::thread releaser([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        held->reset();
    });
    auto waited = AcquireFileLock(file, std::chrono::seconds(5));
    releaser.join();
    ASSERT_TRUE(waited) << waited.error().message;
    EXPECT_TRUE(*waited);
}

TEST_F(StoreTest, StateFileMergesAndKeepsUnknownKeys) {
    TempDir dir;
    WriteText(dir / "update.json", R"({"future_key":{"a":1},"phase":"old"})");
    ASSERT_TRUE(UpdateState(dir / "update.json", [](nlohmann::json& state) { state["phase"] = "ready"; }));
    auto state = LoadStateOrEmpty(dir / "update.json");
    EXPECT_EQ(state["phase"], "ready");
    EXPECT_EQ(state["future_key"]["a"], 1);
    EXPECT_EQ(state["schema_version"], 1);
    struct stat info{};
    ASSERT_EQ(stat((dir / "update.json").c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600u);
}

TEST_F(StoreTest, ConcurrentStateUpdatesKeepEveryChange) {
    TempDir dir;
    const Path file = dir / "update.json";
    constexpr int kEach = 200;
    const auto count = [&](const char* key) {
        for (int i = 0; i < kEach; ++i) {
            ASSERT_TRUE(UpdateState(file, [&](nlohmann::json& state) { state[key] = state.value(key, 0) + 1; }));
        }
    };
    std::thread launcher(count, "launcher");
    std::thread updater(count, "updater");
    launcher.join();
    updater.join();
    const auto state = LoadStateOrEmpty(file);
    EXPECT_EQ(state.value("launcher", 0), kEach);
    EXPECT_EQ(state.value("updater", 0), kEach);
}

}  // namespace
}  // namespace nightcap::update
