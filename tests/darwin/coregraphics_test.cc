// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/foundation.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;

class DarwinCoreGraphics : public ::testing::Test {
 protected:
  void SetUp() override {
    attach_thread();
    linker_ = new loader::Linker({});
    linker_->add_host_library(make_libsystem());
    linker_->add_host_library(make_libobjc());
    linker_->add_host_library(make_foundation());
    linker_->add_host_library(make_corefoundation());
    linker_->add_host_library(make_coregraphics());
    attach_objc(*linker_);
    const Result<void> loaded = linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "coregraphics_probe");
    ASSERT_TRUE(loaded) << loaded.error().message;
    set_loaded_images(linker_->images());
    set_linker(linker_);
    char* argv[] = {const_cast<char*>("coregraphics_probe"), nullptr};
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

TEST_F(DarwinCoreGraphics, ReportsOneDisplay) { EXPECT_EQ(call("_probe_display"), 31); }

TEST_F(DarwinCoreGraphics, EventsCanBeCreatedPostedAndReleased) { EXPECT_EQ(call("_probe_event"), 1); }

}  // namespace
}  // namespace nightcap::darwin
