// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

namespace fs = std::filesystem;
using testing::probe;

enum Flag { kHidden = 0, kPackage = 1, kAlias = 2 };

class DarwinCfUrl : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = fs::temp_directory_path() / ("nightcap-cfurl-" + std::to_string(getpid()));
        fs::create_directories(root_ / "Thing.app");
        fs::create_directories(root_ / "plain");
        std::ofstream(root_ / "file.txt") << "x";
        std::ofstream(root_ / ".hidden") << "x";
        fs::create_symlink(root_ / "file.txt", root_ / "link");

        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        attach_objc(*linker_);
        const Result<void> loaded = linker_->load_executable(fs::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "url_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("url_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }
    void TearDown() override {
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }

    template <typename Fn>
    Fn fn(const char* name) {
        const Fn found = probe<Fn>(linker_, name);
        EXPECT_NE(found, nullptr) << name;
        return found;
    }
    int flag(const fs::path& path, Flag which) {
        return fn<int (*)(const char*, int)>("_probe_flag")(path.c_str(), which);
    }

    fs::path root_;
    loader::Linker* linker_ = nullptr;
    char out_[4096] = {};
};

TEST_F(DarwinCfUrl, ResolvesRelativeUrlsAgainstABase) {
    const auto absolute = fn<int (*)(const char*, const char*, char*, long)>("_probe_absolute_path");
    ASSERT_EQ(absolute(root_.c_str(), "plain/../file.txt", out_, sizeof out_), 1);
    EXPECT_EQ(fs::path(out_), root_ / "file.txt");
}

TEST_F(DarwinCfUrl, KeepsTheStringItWasMadeFrom) {
    const auto from_bytes = fn<int (*)(const char*, char*, long)>("_probe_string_from_bytes");
    ASSERT_EQ(from_bytes("https://www.roblox.com/develop?tab=1", out_, sizeof out_), 1);
    EXPECT_STREQ(out_, "https://www.roblox.com/develop?tab=1");
    EXPECT_EQ(fn<int (*)(const char*)>("_probe_string_is_kept")("https://create.roblox.com/"), 1);
}

TEST_F(DarwinCfUrl, DropsTheLastPathComponent) {
    ASSERT_EQ(fn<int (*)(const char*, char*, long)>("_probe_parent")((root_ / "file.txt").c_str(), out_, sizeof out_),
              1);
    // A folder's file path drops the URL's trailing slash.
    EXPECT_EQ(fs::path(out_), root_);
}

TEST_F(DarwinCfUrl, AnswersFileFlagsWithTheSharedBooleans) {
    EXPECT_EQ(flag(root_ / ".hidden", kHidden), 1);
    EXPECT_EQ(flag(root_ / "file.txt", kHidden), 0);
    EXPECT_EQ(flag(root_ / "Thing.app", kPackage), 1);
    EXPECT_EQ(flag(root_ / "plain", kPackage), 0);
    // A Mac calls a symbolic link an alias file too; Qt tells the two apart with lstat.
    EXPECT_EQ(flag(root_ / "link", kAlias), 1);
    EXPECT_EQ(flag(root_ / "file.txt", kAlias), 0);
    EXPECT_EQ(flag(root_ / "missing", kHidden), -2);
}

TEST_F(DarwinCfUrl, AFailedLookupSaysWhy) {
    const auto error = fn<long (*)(const char*, char*, long, int*)>("_probe_error");
    int described = 0;
    const std::string missing = "file://" + (root_ / "missing").string();
    EXPECT_EQ(error(missing.c_str(), out_, sizeof out_, &described), 260);
    EXPECT_STREQ(out_, "NSCocoaErrorDomain");
    EXPECT_EQ(described, 1);
    EXPECT_EQ(error("https://www.roblox.com/", out_, sizeof out_, &described), 262);
}

TEST_F(DarwinCfUrl, NamesTheFile) {
    ASSERT_EQ(fn<int (*)(const char*, char*, long)>("_probe_name")((root_ / "Thing.app").c_str(), out_, sizeof out_),
              1);
    EXPECT_STREQ(out_, "Thing.app");
}

TEST_F(DarwinCfUrl, FindsTheVolumeAndItsSpace) {
    ASSERT_EQ(fn<int (*)(const char*, char*, long)>("_probe_volume")(root_.c_str(), out_, sizeof out_), 1);
    const fs::path volume = fs::path(out_).lexically_normal();
    struct stat file{}, top{}, above{};
    ASSERT_EQ(stat(root_.c_str(), &file), 0);
    ASSERT_EQ(stat(volume.c_str(), &top), 0);
    EXPECT_EQ(top.st_dev, file.st_dev);
    const fs::path parent = volume.has_relative_path() ? volume.parent_path() : volume;
    if (parent != volume && stat(parent.c_str(), &above) == 0) {
        EXPECT_NE(above.st_dev, file.st_dev) << volume;
    }

    struct statvfs disk{};
    ASSERT_EQ(statvfs(root_.c_str(), &disk), 0);
    const auto capacity = fn<long long (*)(const char*, int)>("_probe_capacity");
    EXPECT_EQ(capacity(root_.c_str(), 0), static_cast<long long>(disk.f_blocks * disk.f_frsize));
    EXPECT_GT(capacity(root_.c_str(), 1), 0);
}

TEST_F(DarwinCfUrl, ReturnsSeveralPropertiesAtOnce) {
    const auto properties = fn<long (*)(const char*)>("_probe_properties");
    EXPECT_EQ(properties((root_ / "file.txt").c_str()), 2);
    EXPECT_EQ(properties((root_ / "missing").c_str()), -1);
}

}  // namespace
}  // namespace nightcap::darwin
