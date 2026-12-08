// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <string>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include "probe_image.h"

namespace nightcap::darwin {
namespace {

namespace fs = std::filesystem;
using testing::load_probe;
using testing::probe;

class DarwinFile : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        linker_ = load_probe("file_probe");
        std::string pattern = (fs::temp_directory_path() / "nightcap-file-XXXXXX").string();
        ASSERT_NE(mkdtemp(pattern.data()), nullptr);
        dir_ = new std::string(pattern);
    }

    static void TearDownTestSuite() {
        if (dir_ != nullptr) fs::remove_all(*dir_);
        delete dir_;
        dir_ = nullptr;
    }

    static int run(const char* name) { return probe<int (*)(const char*)>(linker_, name)(dir_->c_str()); }

    static loader::Linker* linker_;
    static std::string* dir_;
};

loader::Linker* DarwinFile::linker_ = nullptr;
std::string* DarwinFile::dir_ = nullptr;

TEST_F(DarwinFile, OpenFlagsAndFcntl) { EXPECT_EQ(run("_probe_open_and_fcntl"), 0); }
TEST_F(DarwinFile, StatLayout) { EXPECT_EQ(run("_probe_stat"), 0); }
TEST_F(DarwinFile, DirectoryEntries) { EXPECT_EQ(run("_probe_directory"), 0); }
TEST_F(DarwinFile, PollEvents) { EXPECT_EQ(probe<int (*)()>(linker_, "_probe_poll")(), 0); }
TEST_F(DarwinFile, IoctlSetsCloseOnExec) { EXPECT_EQ(probe<int (*)()>(linker_, "_probe_fioclex")(), 0); }
TEST_F(DarwinFile, AnonymousMmapAndDontneed) { EXPECT_EQ(probe<int (*)()>(linker_, "_probe_mmap")(), 0); }

TEST_F(DarwinFile, ExtendedAttributes) {
    const int result = run("_probe_xattr");
    if (result == -1) GTEST_SKIP() << "no user xattrs on " << *dir_;
    EXPECT_EQ(result, 0);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
