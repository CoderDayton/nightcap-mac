// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <filesystem>

#include "nightcap/darwin/usr_libs.h"
#include "probe_image.h"

#if defined(NIGHTCAP_DARWIN_FIXTURE_DIR)

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinZlib : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libz());
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "zlib_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        char* argv[] = {const_cast<char*>("zlib_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }
    static inline loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinZlib, Crc32MatchesTheStandardCheckValue) {
    const char text[] = "123456789";
    EXPECT_EQ(probe<unsigned long (*)(const char*, unsigned)>(linker_, "_probe_crc32")(text, 9), 0xCBF43926ul);
}

TEST_F(DarwinZlib, CompressesAndUncompresses) { EXPECT_EQ(probe<int (*)()>(linker_, "_probe_round_trip")(), 1); }

TEST_F(DarwinZlib, StreamsGzipWithTheMacStreamLayout) {
    EXPECT_EQ(probe<int (*)()>(linker_, "_probe_gzip_stream")(), 1);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
