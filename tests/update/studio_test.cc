// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/stat.h>

#include <fstream>
#include <map>

#include "update/core/run_update.h"
#include "update/core/state_file.h"
#include "update/roblox/studio_product.h"
#include "update/roblox/unpack.h"
#include "update/test_support.h"

namespace nightcap::update {
namespace {

using testing::ClientVersion;
using testing::ReadText;
using testing::TempDir;
using testing::WriteZip;
using testing::ZipItem;

constexpr char kApp[] = "RobloxStudio.app/";
constexpr char kCore[] = "RobloxStudio.app/Contents/Frameworks/QtCore.framework/";

// Links come before the files they name, the way Roblox's archive lists them.
std::vector<ZipItem> StudioItems(const std::string& version, const std::string& executable) {
    const std::string app = kApp;
    const std::string core = kCore;
    return {
        {app + "Contents/", "", false, false},
        {app + "Contents/Info.plist", testing::InfoPlist(version, "RobloxStudio"), false, false},
        {app + "Contents/MacOS/RobloxStudio", executable, false, false},
        {app + "Contents/Resources/", "", false, false},
        {app + "Contents/Resources/content.txt", "hello studio\n", false, false},
        {core + "Versions/Current", "5", true, false},
        {core + "QtCore", "Versions/Current/QtCore", true, false},
        {core + "Resources", "Versions/Current/Resources", true, false},
        {core + "Versions/5/QtCore", "qt core", false, false},
        {core + "Versions/5/Resources/Info.plist", "<plist/>", false, false}};
}

void MakeWritable(const Path& root) {
    std::error_code error;
    (void)chmod(root.c_str(), 0755);
    for (std::filesystem::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        if (it->symlink_status(error).type() == std::filesystem::file_type::directory)
            (void)chmod(it->path().c_str(), 0755);
    }
}

class StudioTest : public ::testing::Test {
protected:
    void SetUp() override {
        executable_ = testing::FixtureExecutable();
        if (!executable_) GTEST_SKIP() << "the Mach-O fixture is not built";
    }
    void TearDown() override {
        if (std::filesystem::exists(dir_ / "target")) MakeWritable(dir_ / "target");
    }

    UnpackRequest Request(const Path& zip, const ClientKind& kind = kStudioClient) {
        UnpackRequest request;
        request.archive = zip;
        request.target_dir = dir_ / "target";
        request.expected_version_name = "0.750.0.1";
        request.client_version = ClientVersion('a');
        request.kind = &kind;
        std::filesystem::create_directories(request.target_dir);
        return request;
    }

    TempDir dir_;
    std::optional<std::string> executable_;
};

TEST_F(StudioTest, UnpacksFrameworkLinksAndVerifiesThem) {
    WriteZip(dir_ / "s.zip", StudioItems("0.750.0.1", *executable_));
    auto metadata = UnpackClientArchive(Request(dir_ / "s.zip"));
    ASSERT_TRUE(metadata) << metadata.error().message;

    const Path core = dir_ / "target" / kCore;
    EXPECT_TRUE(std::filesystem::is_symlink(core / "Versions" / "Current"));
    EXPECT_EQ(std::filesystem::read_symlink(core / "Versions" / "Current"), "5");
    EXPECT_EQ(ReadText(core / "QtCore"), "qt core");
    EXPECT_EQ(ReadText(core / "Resources" / "Info.plist"), "<plist/>");
    EXPECT_TRUE(std::filesystem::exists(ExecutablePath(dir_ / "target", kStudioClient)));

    EXPECT_EQ(metadata->ToJson()["client"], "MacStudio");
    auto read = ReadPayloadMetadata(dir_ / "target", kStudioClient);
    ASSERT_TRUE(read) << read.error().message;
    EXPECT_FALSE(ReadPayloadMetadata(dir_ / "target"));
    auto verified = VerifyPayloadFull(dir_ / "target", *read, kStudioClient);
    EXPECT_TRUE(verified) << verified.error().message;
}

TEST_F(StudioTest, ARetargetedLinkFailsVerification) {
    WriteZip(dir_ / "s.zip", StudioItems("0.750.0.1", *executable_));
    auto metadata = UnpackClientArchive(Request(dir_ / "s.zip"));
    ASSERT_TRUE(metadata) << metadata.error().message;
    MakeWritable(dir_ / "target");
    const Path link = dir_ / "target" / kCore / "QtCore";
    std::filesystem::remove(link);
    std::filesystem::create_symlink("Versions/5/Resources/Info.plist", link);
    EXPECT_FALSE(VerifyPayloadFull(dir_ / "target", *metadata, kStudioClient));
}

TEST_F(StudioTest, ALinkSwappedForAFileFailsVerification) {
    WriteZip(dir_ / "s.zip", StudioItems("0.750.0.1", *executable_));
    auto metadata = UnpackClientArchive(Request(dir_ / "s.zip"));
    ASSERT_TRUE(metadata) << metadata.error().message;
    MakeWritable(dir_ / "target");
    const Path link = dir_ / "target" / kCore / "QtCore";
    std::filesystem::remove(link);
    testing::WriteText(link, std::string("symlink\0", 8) + "Versions/Current/QtCore");
    EXPECT_FALSE(VerifyPayloadFull(dir_ / "target", *metadata, kStudioClient));
}

TEST_F(StudioTest, RejectsLinksThatCouldLeaveTheirFramework) {
    const std::string core = kCore;
    const std::vector<std::pair<std::string, std::string>> unsafe = {
        {core + "Escape", "../../MacOS/RobloxStudio"},
        {core + "Absolute", "/etc/passwd"},
        {core + "Empty", ""},
        {core + "Doubled", "Versions//5"},
        {core + "Dotted", "./Versions"},
        {core + "Versions/Current/Through", "QtCore"},
        {std::string(kApp) + "Contents/MacOS/Loose", "RobloxStudio"},
    };
    for (const auto& [name, target] : unsafe) {
        auto items = StudioItems("0.750.0.1", *executable_);
        items.push_back({name, target, true, false});
        WriteZip(dir_ / "bad.zip", items);
        auto metadata = UnpackClientArchive(Request(dir_ / "bad.zip"));
        EXPECT_FALSE(metadata) << name << " -> " << target;
        if (std::filesystem::exists(dir_ / "target")) MakeWritable(dir_ / "target");
        std::filesystem::remove_all(dir_ / "target");
        std::filesystem::remove(dir_ / "bad.zip");
    }
}

TEST_F(StudioTest, ThePlayerStillRejectsEveryLink) {
    auto items = testing::ClientItems("0.750.0.1", *executable_);
    items.push_back({"RobloxPlayer.app/Contents/Frameworks/A.framework/Versions/Current", "5", true, false});
    WriteZip(dir_ / "p.zip", items);
    UnpackRequest request = Request(dir_ / "p.zip", kPlayerClient);
    EXPECT_FALSE(UnpackClientArchive(request));
}

TEST(StudioRelease, NamesTheStudioAppArchive) {
    const ReleaseInfo release = ReleaseFor("0.750.0.1", ClientVersion('a'), kStudioClient);
    EXPECT_EQ(release.url, "https://setup.rbxcdn.com/mac/" + ClientVersion('a') + "-RobloxStudioApp.zip");
    EXPECT_EQ(ReleaseFor("0.750.0.1", ClientVersion('a')).url,
              "https://setup.rbxcdn.com/mac/" + ClientVersion('a') + "-RobloxPlayer.zip");
}

class StudioFlowTest : public StudioTest {
protected:
    void SetUp() override {
        StudioTest::SetUp();
        if (IsSkipped()) return;
        env_.data_root = dir_ / "data" / "studio";
        env_.config_file = dir_ / "config.yaml";
        env_.discover = [this]() -> Result<ReleaseInfo> {
            ++discovers_;
            return ReleaseFor(version_, ClientVersion(digit_), kStudioClient);
        };
        env_.download = [this](RunContext&, const Candidate& candidate, const Path& destination) -> Result<void> {
            ++downloads_;
            if (download_fails_) return fail("offline");
            EXPECT_EQ(candidate.release.url, ReleaseFor(version_, ClientVersion(digit_), kStudioClient).url);
            WriteZip(dir_ / "s.zip", StudioItems(version_, *executable_));
            std::filesystem::create_directories(destination.parent_path());
            std::filesystem::copy_file(dir_ / "s.zip", destination, std::filesystem::copy_options::overwrite_existing);
            return {};
        };
        std::filesystem::create_directories(env_.data_root);
    }
    void TearDown() override {
        if (std::filesystem::exists(dir_ / "data")) MakeWritable(dir_ / "data");
        StudioTest::TearDown();
    }

    RunOutcome Run(const RunOptions& options = {}) {
        StudioProduct product(env_);
        RunServices services;
        services.cache_dir = dir_ / "cache" / "update";
        return RunUpdate(product, options, services);
    }

    Assessment Assess(bool online) {
        StudioProduct product(env_);
        return product.Assess(product.OpenStore(std::chrono::milliseconds(0)), online);
    }

    std::vector<std::string> Payloads() const {
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator(env_.data_root / "payloads")) {
            names.push_back(entry.path().filename().string());
        }
        return names;
    }

    StudioEnvironment env_;
    std::string version_ = "0.750.0.1";
    char digit_ = 'a';
    bool download_fails_ = false;
    int discovers_ = 0;
    int downloads_ = 0;
};

TEST_F(StudioFlowTest, InstallsWithoutATestLaunchAndThenStaysPut) {
    const RunOutcome first = Run();
    ASSERT_EQ(first.exit_code, 0) << first.message;
    EXPECT_EQ(first.installed_version, "0.750.0.1");
    EXPECT_EQ(downloads_, 1);

    const auto current = nlohmann::json::parse(ReadText(env_.data_root / "current.json"), nullptr, false);
    ASSERT_TRUE(current.is_object());
    const std::string id = current["payload_id"].get<std::string>();
    const Path payload = env_.data_root / "payloads" / id;
    EXPECT_TRUE(std::filesystem::exists(ExecutablePath(payload, kStudioClient)));
    EXPECT_TRUE(std::filesystem::is_symlink(payload / kCore / "Versions" / "Current"));

    const RunOutcome second = Run();
    ASSERT_EQ(second.exit_code, 0) << second.message;
    EXPECT_TRUE(second.installed_version.empty());
    EXPECT_EQ(downloads_, 1);
}

TEST_F(StudioFlowTest, ADamagedInstallIsDownloadedAgain) {
    ASSERT_EQ(Run().exit_code, 0);
    const std::string id = Payloads().front();
    const Path executable = ExecutablePath(env_.data_root / "payloads" / id, kStudioClient);
    MakeWritable(env_.data_root);
    (void)chmod(executable.c_str(), 0644);
    std::ofstream(executable, std::ios::app) << "x";

    const RunOutcome repaired = Run();
    ASSERT_EQ(repaired.exit_code, 0) << repaired.message;
    EXPECT_EQ(downloads_, 2);
    StudioProduct product(env_);
    auto current = product.VerifyCurrent(product.OpenStore(std::chrono::seconds(1)));
    ASSERT_TRUE(current) << current.error().message;
    EXPECT_EQ(current->payload_id, id);
}

TEST_F(StudioFlowTest, ANewerStudioDoesNotBlock) {
    ASSERT_EQ(Run().exit_code, 0);
    version_ = "0.751.0.1";
    digit_ = 'b';
    download_fails_ = true;
    (void)Run();
    const nlohmann::json state = LoadStateOrEmpty(env_.data_root / "update.json");
    EXPECT_EQ(state["stale"], true);
    EXPECT_NE(state["phase"], "blocked");
}

TEST_F(StudioFlowTest, AssessNamesANewerStudioButNeverRequiresIt) {
    env_.measure = [](const ReleaseInfo& release) -> Result<std::uint64_t> {
        EXPECT_TRUE(release.url.ends_with("-RobloxStudioApp.zip")) << release.url;
        return std::uint64_t{42};
    };
    const Assessment missing = Assess(true);
    EXPECT_EQ(missing.state, RobloxState::kMissing);
    EXPECT_EQ(missing.download_size, std::optional<std::uint64_t>(42));

    ASSERT_EQ(Run().exit_code, 0);
    EXPECT_EQ(Assess(true).state, RobloxState::kCurrent);
    version_ = "1.900.0.1";
    digit_ = 'b';
    const Assessment behind = Assess(true);
    EXPECT_EQ(behind.state, RobloxState::kAvailable) << "far enough behind to block the Player";
    EXPECT_EQ(behind.installed, "0.750.0.1");
    EXPECT_EQ(behind.newest, "1.900.0.1");
    const int asked = discovers_;
    EXPECT_EQ(Assess(false).newest, "1.900.0.1");
    EXPECT_EQ(discovers_, asked);
    EXPECT_EQ(downloads_, 1);
}

TEST_F(StudioFlowTest, AnAutomaticUpdateFollowsTheSetting) {
    ASSERT_EQ(Run().exit_code, 0);
    version_ = "0.751.0.1";
    digit_ = 'b';
    RunOptions automatic;
    automatic.automatic = true;
    testing::WriteText(env_.config_file, "version: 1\nupdates:\n  automatic: false\n");
    ASSERT_EQ(Run(automatic).exit_code, 0);
    EXPECT_EQ(downloads_, 1);
    testing::WriteText(env_.config_file, "version: 1\nupdates:\n  automatic: true\n");
    const RunOutcome updated = Run(automatic);
    ASSERT_EQ(updated.exit_code, 0) << updated.message;
    EXPECT_EQ(updated.installed_version, "0.751.0.1");
    RunOptions start;
    start.startup_preflight = true;
    version_ = "0.752.0.1";
    digit_ = 'c';
    ASSERT_EQ(Run(start).exit_code, 0);
    EXPECT_EQ(downloads_, 2) << "starting Studio updated it";
}

TEST_F(StudioFlowTest, AnUpdateKeepsNoRollback) {
    ASSERT_EQ(Run().exit_code, 0);
    version_ = "0.751.0.1";
    digit_ = 'b';
    const RunOutcome updated = Run();
    ASSERT_EQ(updated.exit_code, 0) << updated.message;
    EXPECT_EQ(updated.installed_version, "0.751.0.1");

    const std::vector<std::string> payloads = Payloads();
    ASSERT_EQ(payloads.size(), 1u);
    EXPECT_TRUE(payloads.front().starts_with(ClientVersion('b')));
    EXPECT_FALSE(std::filesystem::exists(env_.data_root / "previous_good.json"));
}

TEST_F(StudioFlowTest, AnUpdateWhileStudioIsOpenKeepsItsBuildUntilItCloses) {
    ASSERT_EQ(Run().exit_code, 0);
    bool open = true;
    env_.in_use = [&open] { return open; };
    version_ = "0.751.0.1";
    digit_ = 'b';
    const RunOutcome updated = Run();
    ASSERT_EQ(updated.exit_code, 0) << updated.message;
    EXPECT_EQ(updated.installed_version, "0.751.0.1");
    EXPECT_NE(updated.message.find("restart it to use"), std::string::npos) << updated.message;
    EXPECT_EQ(Payloads().size(), 2u);

    // Still open: nothing new, and the old build still stays.
    const RunOutcome again = Run();
    ASSERT_EQ(again.exit_code, 0) << again.message;
    EXPECT_EQ(Payloads().size(), 2u);

    open = false;
    const RunOutcome closed = Run();
    ASSERT_EQ(closed.exit_code, 0) << closed.message;
    const std::vector<std::string> payloads = Payloads();
    ASSERT_EQ(payloads.size(), 1u);
    EXPECT_TRUE(payloads.front().starts_with(ClientVersion('b')));
}

TEST_F(StudioFlowTest, VerifyCurrentCatchesAChangedExecutable) {
    ASSERT_EQ(Run().exit_code, 0);
    StudioProduct product(env_);
    const auto current = product.VerifyCurrent(product.OpenStore(std::chrono::seconds(1)));
    ASSERT_TRUE(current) << current.error().message;

    MakeWritable(env_.data_root);
    const Path executable = ExecutablePath(env_.data_root / "payloads" / current->payload_id, kStudioClient);
    ASSERT_EQ(chmod(executable.c_str(), 0644), 0);
    testing::WriteText(executable, ReadText(executable) + "tampered");
    EXPECT_FALSE(product.VerifyCurrent(product.OpenStore(std::chrono::seconds(1))));
}

}  // namespace
}  // namespace nightcap::update
