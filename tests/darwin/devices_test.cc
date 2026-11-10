// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include "darwin/objc_runtime.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
void ensure_foundation_defined();
namespace {

class DarwinDevices : public ::testing::Test {
 protected:
  void SetUp() override {
    attach_thread();
    ensure_foundation_defined();
  }

  static objc::Id cls(const char* name) { return reinterpret_cast<objc::Id>(objc::class_named(name)); }
  static std::uint64_t count(objc::Id array) { return objc::send<std::uint64_t>(array, objc::sel_register("count")); }
};

TEST_F(DarwinDevices, NoCameraIsListedOrDefault) {
  const objc::Id video = objc::send<objc::Id>(cls("NSString"), objc::sel_register("stringWithUTF8String:"), "vide");
  const objc::Id all = objc::send<objc::Id>(cls("AVCaptureDevice"), objc::sel_register("devicesWithMediaType:"), video);
  ASSERT_NE(all, nullptr);
  EXPECT_EQ(count(all), 0u);
  EXPECT_EQ(objc::send<objc::Id>(cls("AVCaptureDevice"), objc::sel_register("defaultDeviceWithMediaType:"), video), nullptr);
}

TEST_F(DarwinDevices, WebPreferencesAreOneSharedObjectThatTakesFlags) {
  const objc::Id first = objc::send<objc::Id>(cls("WebPreferences"), objc::sel_register("standardPreferences"));
  ASSERT_NE(first, nullptr);
  EXPECT_EQ(objc::send<objc::Id>(cls("WebPreferences"), objc::sel_register("standardPreferences")), first);
  objc::send<void>(first, objc::sel_register("setPlugInsEnabled:"), static_cast<signed char>(1));
}

}  // namespace
}  // namespace nightcap::darwin
