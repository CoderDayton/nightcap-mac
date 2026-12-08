// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>

#include "darwin/libsystem/identity.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/iokit.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinIOKit : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_iokit());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "iokit_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("iokit_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }

    std::string platform_string(const char* key, int by_path) {
        char out[128] = {};
        const int length = probe<int (*)(const char*, int, char*, int)>(linker_, "_probe_platform_string")(
            key, by_path, out, sizeof out);
        return length < 0 ? std::string("<none>") : std::string(out, static_cast<std::size_t>(length));
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinIOKit, PlatformIdentityIsTheMachineIdentity) {
    if (!identity::host_uuid()) GTEST_SKIP() << "no machine-id";
    const std::string uuid = platform_string("IOPlatformUUID", 0);
    const std::string serial = platform_string("IOPlatformSerialNumber", 0);
    EXPECT_EQ(uuid, *identity::host_uuid_string());
    EXPECT_EQ(uuid.size(), 36u);
    EXPECT_EQ(serial, *identity::host_serial());
    EXPECT_EQ(serial.size(), 12u);
    EXPECT_EQ(serial.substr(0, 3), "C02");
    EXPECT_EQ(serial.find_first_of("AEIOUBSZ"), std::string::npos) << serial;
    EXPECT_EQ(platform_string("IOPlatformUUID", 1), uuid) << "IOService:/ is the same entry";
    EXPECT_EQ(platform_string("IOPlatformSerialNumber", 0), serial) << "stable across calls";
}

TEST_F(DarwinIOKit, ModelAndManufacturerAreNulTerminatedData) {
    for (const auto& [key, expected] :
         {std::pair{"model", identity::kModel}, std::pair{"manufacturer", "Apple Inc."}}) {
        char out[64];
        std::fill_n(out, sizeof out, '\x7f');
        const int length =
            probe<int (*)(const char*, char*, int)>(linker_, "_probe_platform_data")(key, out, sizeof out);
        ASSERT_EQ(length, static_cast<int>(std::strlen(expected) + 1));
        EXPECT_EQ(std::string(out, static_cast<std::size_t>(length)), std::string(expected, std::strlen(expected) + 1));
    }
}

TEST_F(DarwinIOKit, TheDisplayReportsTheVideoMemoryItIsGiven) {
    const auto memory = probe<long long (*)(std::uint32_t)>(linker_, "_probe_display_memory");
    set_video_memory_size(0);
    EXPECT_EQ(memory(kDisplayService), 64);
    set_video_memory_size(1536ULL << 20);
    EXPECT_EQ(memory(kDisplayService), 1536);
    set_video_memory_size(0);
    EXPECT_EQ(memory(7), -1);
}

TEST_F(DarwinIOKit, UnknownLookupsFindNothing) {
    const int expected = identity::host_uuid() ? 31 : 15;
    EXPECT_EQ(probe<int (*)()>(linker_, "_probe_unknown_lookups")(), expected);
}

}  // namespace
}  // namespace nightcap::darwin
