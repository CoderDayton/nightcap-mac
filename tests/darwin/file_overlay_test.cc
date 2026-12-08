// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "darwin/libsystem/file_overlay.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
namespace {

namespace fs = std::filesystem;

// Mappings stay for the process, so each test uses folders of its own.
class FileOverlay : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        root_ = fs::temp_directory_path() / ("nightcap-overlay-" + std::to_string(getpid()) + "-" + test->name());
        fs::remove_all(root_);
        fs::create_directories(root_ / "bundle/Resources/sky");
        fs::create_directories(root_ / "overlay/sky");
    }
    void TearDown() override { fs::remove_all(root_); }

    static void Touch(const fs::path& file) { std::ofstream(file) << "x"; }
    static std::string Read(const fs::path& path) {
        std::string storage;
        return overlay_read_path(path.c_str(), storage);
    }

    fs::path root_;
};

TEST_F(FileOverlay, AFileTheOverlayHoldsIsReadFromIt) {
    Touch(root_ / "overlay/sky/bk.tex");
    overlay_directory(root_ / "bundle/Resources", root_ / "overlay");
    EXPECT_EQ(Read(root_ / "bundle/Resources/sky/bk.tex"), (root_ / "overlay/sky/bk.tex").string());
}

TEST_F(FileOverlay, AFileTheOverlayLacksIsReadFromTheBundle) {
    overlay_directory(root_ / "bundle/Resources", root_ / "overlay");
    EXPECT_EQ(Read(root_ / "bundle/Resources/sky/up.tex"), (root_ / "bundle/Resources/sky/up.tex").string());
}

TEST_F(FileOverlay, APathThroughDotDotIsCovered) {
    Touch(root_ / "overlay/sky/bk.tex");
    overlay_directory(root_ / "bundle/Resources", root_ / "overlay");
    EXPECT_EQ(Read(root_ / "bundle/MacOS/../Resources/sky/bk.tex"), (root_ / "overlay/sky/bk.tex").string());
}

TEST_F(FileOverlay, ANameThatOnlySharesAPrefixIsNotCovered) {
    fs::create_directories(root_ / "overlay2");
    Touch(root_ / "overlay/x");
    overlay_directory(root_ / "bundle/Resources", root_ / "overlay");
    EXPECT_EQ(Read(root_ / "bundle/Resources2/x"), (root_ / "bundle/Resources2/x").string());
}

TEST_F(FileOverlay, AMappedFileWinsOverItsDirectory) {
    Touch(root_ / "overlay/settings.json");
    Touch(root_ / "nightcap.json");
    overlay_directory(root_ / "bundle/Resources", root_ / "overlay");
    overlay_file(root_ / "bundle/Resources/settings.json", root_ / "nightcap.json");
    EXPECT_EQ(Read(root_ / "bundle/Resources/settings.json"), (root_ / "nightcap.json").string());
}

}  // namespace
}  // namespace nightcap::darwin
