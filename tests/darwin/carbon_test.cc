// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinCarbon : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_carbon());
        attach_objc(*linker_);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "carbon_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("carbon_probe"), nullptr};
        char* envp[] = {nullptr};
        const Result<void> initialized = linker_->run_initializers(1, argv, envp);
        ASSERT_TRUE(initialized) << initialized.error().message;
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinCarbon, InputSourceReportsEnglish) { EXPECT_EQ(call("_probe_language_is_english"), 1); }

TEST_F(DarwinCarbon, InputSourceCarriesLayoutData) { EXPECT_GT(call("_probe_layout_data_length"), 0); }

TEST_F(DarwinCarbon, MissingSourceHasNoProperties) { EXPECT_EQ(call("_probe_missing_source_property"), 1); }

TEST_F(DarwinCarbon, KeyboardChangeNotificationIsNamed) { EXPECT_EQ(call("_probe_notification_name_set"), 1); }

TEST_F(DarwinCarbon, KeyboardIsAnsiType40) { EXPECT_EQ(call("_probe_keyboard_type"), 40040); }

TEST_F(DarwinCarbon, LayoutTypeFollowsTheKeyboardType) {
    EXPECT_EQ(call("_probe_layout_type_ansi"), 1);
    EXPECT_EQ(call("_probe_layout_type_iso"), 1);
    EXPECT_EQ(call("_probe_layout_type_jis"), 1);
}

}  // namespace
}  // namespace nightcap::darwin
