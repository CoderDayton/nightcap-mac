// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <openssl/evp.h>
#include <openssl/pem.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "test_support.h"
#include "update/core/run_update.h"
#include "update/nightcap/product.h"

namespace nightcap::update {
namespace {

using testing::ReadText;
using testing::TempDir;
using testing::WriteText;

constexpr char kDownloads[] = "https://github.com/CoderDayton/nightcap-mac/releases/download/v0.2.0/";

class SigningKey {
public:
    SigningKey() : key_(EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519"), EVP_PKEY_free) {
        BIO* bio = BIO_new(BIO_s_mem());
        PEM_write_bio_PUBKEY(bio, key_.get());
        char* data = nullptr;
        const long size = BIO_get_mem_data(bio, &data);
        public_pem_.assign(data, static_cast<std::size_t>(size));
        BIO_free(bio);
    }
    const std::string& public_pem() const { return public_pem_; }
    std::string Sign(const std::string& message) const {
        std::string signature(64, '\0');
        std::size_t length = signature.size();
        EVP_MD_CTX* context = EVP_MD_CTX_new();
        EVP_DigestSignInit(context, nullptr, nullptr, nullptr, key_.get());
        EVP_DigestSign(context, reinterpret_cast<unsigned char*>(signature.data()), &length,
                       reinterpret_cast<const unsigned char*>(message.data()), message.size());
        EVP_MD_CTX_free(context);
        return signature;
    }

private:
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key_;
    std::string public_pem_;
};

// A GitHub release of 0.2.0 served from memory.
class Release {
public:
    explicit Release(const SigningKey& key) : key_(key) {}

    void Add(const std::string& name, const std::string& content) { files_[name] = content; }
    void Sign() {
        std::string sums;
        for (const auto& [name, content] : files_) sums += Sha256Hex(content) + "  " + name + "\n";
        files_["SHA256SUMS"] = sums;
        files_["SHA256SUMS.sig"] = key_.Sign(sums);
    }
    std::string Api() const {
        nlohmann::json assets = nlohmann::json::array();
        for (const auto& [name, content] : files_) {
            assets.push_back({{"name", name}, {"size", content.size()}, {"browser_download_url", kDownloads + name}});
        }
        return DumpJson({{"tag_name", "v0.2.0"}, {"html_url", "https://example.invalid/v0.2.0"}, {"assets", assets}});
    }
    Result<std::string> Fetch(const DownloadRequest& request) {
        fetched.push_back(request.url);
        if (offline) return fail("could not resolve host");
        if (request.url == kLatestReleaseUrl) return Api();
        if (request.url.rfind(kDownloads, 0) == 0) {
            const auto it = files_.find(request.url.substr(std::string(kDownloads).size()));
            if (it != files_.end()) return it->second;
        }
        return fail("404 " + request.url);
    }
    std::map<std::string, std::string>& files() { return files_; }

    std::vector<std::string> fetched;
    bool offline = false;

private:
    const SigningKey& key_;
    std::map<std::string, std::string> files_;
};

class NightcapProductTest : public ::testing::Test {
protected:
    NightcapEnvironment Environment(InstallKind kind) {
        NightcapEnvironment env;
        env.config_file = temp_ / "config.yaml";
        env.data_root = temp_ / "data";
        env.running_version = "0.1.0";
        env.public_key_pem = key_.public_pem();
        env.method.kind = kind;
        env.method.self_update = true;
        env.method.package = "nightcap-mac";
        env.method.appimage = temp_ / "Apps" / "Nightcap-Mac-x86_64.AppImage";
        env.fetch = [this](const DownloadRequest& request) { return release_.Fetch(request); };
        env.download = [this](RunContext&, const Candidate& candidate, const Path& destination) -> Result<void> {
            downloads_.push_back(candidate.release.url);
            const std::string name = candidate.release.url.substr(std::string(kDownloads).size());
            WriteText(destination, served_.count(name) != 0 ? served_[name] : release_.files()[name]);
            return {};
        };
        env.run = [this](const std::vector<std::string>& argv) -> Result<int> {
            runs_.push_back(argv);
            return run_status_;
        };
        env.now = [this] { return now_; };
        return env;
    }

    RunOutcome Update(NightcapProduct& product) {
        RunServices services;
        services.cache_dir = temp_ / "cache";
        return RunUpdate(product, RunOptions{}, services);
    }

    TempDir temp_;
    SigningKey key_;
    Release release_{key_};
    std::map<std::string, std::string> served_;
    std::vector<std::string> downloads_;
    std::vector<std::vector<std::string>> runs_;
    int run_status_ = 0;
    std::int64_t now_ = 1'000'000;
};

TEST_F(NightcapProductTest, AppImageIsReplacedAndTheOldOneKept) {
    const NightcapEnvironment env = Environment(InstallKind::kAppImage);
    WriteText(env.method.appimage, "old appimage", 0755);
    release_.Add("Nightcap-Mac-x86_64.AppImage", "new appimage");
    release_.Add("Nightcap-Mac-x86_64.flatpak", "flatpak");
    release_.Sign();
    NightcapProduct product(env);
    const RunOutcome outcome = Update(product);
    ASSERT_EQ(outcome.exit_code, 0) << outcome.message;
    EXPECT_EQ(ReadText(env.method.appimage), "new appimage");
    EXPECT_EQ(ReadText(env.method.appimage.string() + ".previous"), "old appimage");
    struct stat info{};
    ASSERT_EQ(stat(env.method.appimage.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0755U);
    EXPECT_TRUE(runs_.empty());
    EXPECT_NE(outcome.message.find("0.2.0"), std::string::npos) << outcome.message;
}

TEST_F(NightcapProductTest, UnsignedOrForgedReleasesInstallNothing) {
    const NightcapEnvironment env = Environment(InstallKind::kAppImage);
    WriteText(env.method.appimage, "old appimage", 0755);
    release_.Add("Nightcap-Mac-x86_64.AppImage", "new appimage");
    release_.Sign();
    release_.files()["SHA256SUMS.sig"] = SigningKey().Sign(release_.files()["SHA256SUMS"]);
    NightcapProduct forged(env);
    const RunOutcome outcome = Update(forged);
    EXPECT_EQ(outcome.exit_code, 1);
    EXPECT_NE(outcome.message.find("signature"), std::string::npos) << outcome.message;
    EXPECT_TRUE(downloads_.empty());

    release_.files().erase("SHA256SUMS.sig");
    NightcapProduct unsigned_release(env);
    EXPECT_EQ(Update(unsigned_release).exit_code, 1);
    EXPECT_EQ(ReadText(env.method.appimage), "old appimage");
}

TEST_F(NightcapProductTest, DownloadThatDiffersFromTheSumsIsRefused) {
    const NightcapEnvironment env = Environment(InstallKind::kAppImage);
    WriteText(env.method.appimage, "old appimage", 0755);
    release_.Add("Nightcap-Mac-x86_64.AppImage", "new appimage");
    release_.Sign();
    served_["Nightcap-Mac-x86_64.AppImage"] = "swapped appimage";
    NightcapProduct product(env);
    const RunOutcome outcome = Update(product);
    EXPECT_EQ(outcome.exit_code, 1);
    EXPECT_EQ(ReadText(env.method.appimage), "old appimage");
    EXPECT_FALSE(std::filesystem::exists(env.method.appimage.string() + ".previous"));
}

TEST_F(NightcapProductTest, ArchPackageGoesThroughPkexecPacman) {
    const NightcapEnvironment env = Environment(InstallKind::kArch);
    release_.Add("nightcap-mac-0.2.0-1-x86_64.pkg.tar.zst", "package");
    release_.Sign();
    NightcapProduct product(env);
    const RunOutcome outcome = Update(product);
    ASSERT_EQ(outcome.exit_code, 0) << outcome.message;
    ASSERT_EQ(runs_.size(), 1U);
    const std::vector<std::string> expected_head = {"pkexec", "pacman", "-U", "--noconfirm"};
    ASSERT_EQ(runs_[0].size(), 5U);
    EXPECT_EQ(std::vector<std::string>(runs_[0].begin(), runs_[0].begin() + 4), expected_head);
    EXPECT_EQ(Path(runs_[0][4]).filename(), "nightcap-mac-0.2.0-1-x86_64.pkg.tar.zst");
    EXPECT_FALSE(std::filesystem::exists(runs_[0][4])) << "the installed package's copy is cleaned up";
}

TEST_F(NightcapProductTest, DismissedAdministratorPromptFails) {
    const NightcapEnvironment env = Environment(InstallKind::kDeb);
    release_.Add("nightcap-mac_0.2.0-1_amd64.deb", "package");
    release_.Sign();
    run_status_ = 126;
    NightcapProduct product(env);
    const RunOutcome outcome = Update(product);
    EXPECT_EQ(outcome.exit_code, 1);
    EXPECT_NE(outcome.message.find("dismissed"), std::string::npos) << outcome.message;
    ASSERT_EQ(runs_.size(), 1U);
    EXPECT_EQ(runs_[0][1], "apt-get");
}

TEST_F(NightcapProductTest, CurrentReleaseDownloadsNothing) {
    NightcapEnvironment env = Environment(InstallKind::kAppImage);
    env.running_version = "0.2.0";
    release_.Add("Nightcap-Mac-x86_64.AppImage", "new appimage");
    release_.Sign();
    NightcapProduct product(env);
    const RunOutcome outcome = Update(product);
    EXPECT_EQ(outcome.exit_code, 0) << outcome.message;
    EXPECT_NE(outcome.message.find("newest"), std::string::npos) << outcome.message;
    EXPECT_TRUE(downloads_.empty());
}

TEST_F(NightcapProductTest, InstallsNightcapCannotReplaceAreNotUpdated) {
    NightcapEnvironment env = Environment(InstallKind::kFlatpak);
    env.method.self_update = false;
    env.method.reason = "Flatpak installs its own updates.";
    NightcapProduct product(env);
    const RunOutcome outcome = Update(product);
    EXPECT_EQ(outcome.exit_code, 1);
    EXPECT_TRUE(release_.fetched.empty());
}

TEST_F(NightcapProductTest, InstalledReleaseIsNotInstalledAgain) {
    const NightcapEnvironment env = Environment(InstallKind::kArch);
    release_.Add("nightcap-mac-0.2.0-1-x86_64.pkg.tar.zst", "package");
    release_.Sign();
    NightcapProduct first(env);
    const RunOutcome installed = Update(first);
    ASSERT_EQ(installed.exit_code, 0) << installed.message;
    EXPECT_EQ(installed.installed_version, "0.2.0");
    EXPECT_TRUE(first.Updated(installed));

    // A second launcher, still running 0.1.0, presses Update after the first finished.
    NightcapProduct second(env);
    const RunOutcome again = Update(second);
    ASSERT_EQ(again.exit_code, 0) << again.message;
    EXPECT_EQ(runs_.size(), 1U) << "pkexec ran a second time";
    EXPECT_EQ(downloads_.size(), 1U);
    EXPECT_TRUE(again.installed_version.empty());
    EXPECT_TRUE(second.Updated(again)) << "the newer release is in place";
    EXPECT_NE(again.message.find("restart"), std::string::npos) << again.message;
}

TEST_F(NightcapProductTest, NothingNewerOrABusyLockIsNotAnUpdate) {
    NightcapEnvironment env = Environment(InstallKind::kAppImage);
    env.running_version = "0.2.0";
    WriteText(env.method.appimage, "appimage", 0755);
    release_.Add("Nightcap-Mac-x86_64.AppImage", "new appimage");
    release_.Sign();
    NightcapProduct product(env);
    const RunOutcome current = Update(product);
    ASSERT_EQ(current.exit_code, 0) << current.message;
    EXPECT_FALSE(product.Updated(current));
    EXPECT_FALSE(product.Updated(RunOutcome{0, "another update is running", "", ""}));
}

TEST_F(NightcapProductTest, PackageInstalledButNotRecordedStillCounts) {
    const NightcapEnvironment env = Environment(InstallKind::kArch);
    release_.Add("nightcap-mac-0.2.0-1-x86_64.pkg.tar.zst", "package");
    release_.Sign();
    NightcapProduct product(env);
    // A directory where current.json goes makes the store refuse to record the release.
    std::filesystem::create_directories(product.StoreRoot() / "current.json");
    const RunOutcome outcome = Update(product);
    ASSERT_EQ(outcome.exit_code, 0) << outcome.message;
    EXPECT_EQ(runs_.size(), 1U);
    EXPECT_EQ(outcome.installed_version, "0.2.0");
    EXPECT_TRUE(product.Updated(outcome));
}

TEST_F(NightcapProductTest, CheckAsksGithubEveryTimeAndKeepsTheLastAnswerForOffline) {
    const NightcapEnvironment env = Environment(InstallKind::kAppImage);
    release_.Add("Nightcap-Mac-x86_64.AppImage", "new appimage");
    release_.Sign();
    NightcapProduct product(env);
    auto first = product.Check(false);
    ASSERT_TRUE(first) << first.error().message;
    EXPECT_EQ(first->latest, "0.2.0");
    EXPECT_TRUE(first->newer);
    EXPECT_TRUE(first->can_install);
    EXPECT_EQ(release_.fetched.size(), 1U);

    ASSERT_TRUE(product.Check(false));
    EXPECT_EQ(release_.fetched.size(), 2U) << "a quiet check straight after the last one still asks";

    release_.offline = true;
    auto offline = product.Check(false);
    ASSERT_TRUE(offline) << offline.error().message;
    EXPECT_EQ(offline->latest, "0.2.0");
    EXPECT_TRUE(offline->newer);
    EXPECT_TRUE(offline->can_install);
    EXPECT_FALSE(product.Check(true)) << "a check someone asked for says GitHub didn't answer";
}

TEST_F(NightcapProductTest, OfflineWithNoLastAnswerIsAnError) {
    release_.offline = true;
    NightcapProduct product(Environment(InstallKind::kAppImage));
    EXPECT_FALSE(product.Check(false));
}

TEST_F(NightcapProductTest, CheckExplainsWhyItCannotInstall) {
    NightcapEnvironment env = Environment(InstallKind::kFlatpak);
    env.method.self_update = false;
    env.method.command = "flatpak update io.github.CoderDayton.nightcap-mac";
    env.method.reason = "Flatpak installs its own updates.";
    release_.Add("Nightcap-Mac-x86_64.AppImage", "new appimage");
    release_.Sign();
    NightcapProduct product(env);
    auto status = product.Check(false);
    ASSERT_TRUE(status);
    EXPECT_TRUE(status->newer);
    EXPECT_FALSE(status->can_install);
    EXPECT_EQ(status->ToJson()["command"], "flatpak update io.github.CoderDayton.nightcap-mac");

    NightcapEnvironment keyless = Environment(InstallKind::kAppImage);
    keyless.public_key_pem.clear();
    NightcapProduct no_key(keyless);
    auto missing = no_key.Check(true);
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing->can_install);
    EXPECT_NE(missing->note.find("release key"), std::string::npos);
}

}  // namespace
}  // namespace nightcap::update
