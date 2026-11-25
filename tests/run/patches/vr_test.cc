// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "patches/patches.h"

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

namespace nightcap::run {
namespace {

// getVRDevice with its flag lea, and the ctor's gate on the same flag.
const std::vector<unsigned char> kGetVrDevice = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x48, 0x81, 0xec, 0x38, 0x01, 0x00, 0x00, 0x48, 0x89,
    0xfb, 0x48, 0x8d, 0x05, 0x00, 0x00, 0x00, 0x00, 0x80, 0x38, 0x01, 0x75, 0x4d, 0x4c, 0x8b, 0xb3, 0x50, 0x01,
    0x00, 0x00, 0x4d, 0x85, 0xf6, 0x74, 0x1d, 0x49, 0x8b, 0x06, 0x4c, 0x8d, 0xbd, 0xb0, 0xfe, 0xff, 0xff, 0x4c,
    0x89, 0xff, 0x4c, 0x89, 0xf6, 0xff, 0x50, 0x28, 0x41, 0x80, 0xbf, 0x33, 0x01, 0x00, 0x00, 0x00, 0x75, 0x13,
    0x48, 0x8b, 0xbb, 0x08, 0x01, 0x00, 0x00, 0x48, 0x8b, 0x07, 0xff, 0x90, 0x98, 0x00, 0x00, 0x00};
const std::vector<unsigned char> kGate = {0x48, 0x8d, 0x05, 0x00, 0x00, 0x00, 0x00, 0x80, 0x38, 0x01, 0x75, 0x42,
                                          0xbf, 0x28, 0x02, 0x00, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0x48, 0x89,
                                          0xc3, 0x48, 0x89, 0xc7, 0xbe, 0xf4, 0x01, 0x00, 0x00, 0xba, 0xf4, 0x01,
                                          0x00, 0x00, 0x48, 0x8b, 0x8d, 0x38, 0xfc, 0xff, 0xff};
constexpr std::size_t kGetAt = 0x40, kGateAt = 0x200, kFlagAt = 0x400;

void PointLea(std::vector<unsigned char>& text, std::size_t lea, std::size_t target) {
  const auto offset = static_cast<std::int32_t>(static_cast<std::int64_t>(target) - static_cast<std::int64_t>(lea + 7));
  std::memcpy(&text[lea + 3], &offset, sizeof offset);
}

std::vector<unsigned char> Text(std::size_t gate_flag = kFlagAt) {
  std::vector<unsigned char> text(0x500, 0xcc);
  std::copy(kGetVrDevice.begin(), kGetVrDevice.end(), text.begin() + kGetAt);
  std::copy(kGate.begin(), kGate.end(), text.begin() + kGateAt);
  PointLea(text, kGetAt + 19, kFlagAt);
  PointLea(text, kGateAt, gate_flag);
  return text;
}

TEST(VrPatchTest, FindsBothSitesOnTheSameFlag) {
  std::vector<unsigned char> text = Text();
  const std::optional<VrSites> sites = locate_vr(text);
  ASSERT_TRUE(sites);
  EXPECT_EQ(sites->get_device, text.data() + kGetAt);
  EXPECT_EQ(sites->emulator_gate, text.data() + kGateAt + 10);
  EXPECT_EQ(*sites->emulator_gate, 0x75);
}

TEST(VrPatchTest, RefusesAGateOnAnotherFlag) {
  std::vector<unsigned char> text = Text(kFlagAt + 8);
  EXPECT_FALSE(locate_vr(text));
}

TEST(VrPatchTest, RefusesASecondGate) {
  std::vector<unsigned char> text = Text();
  std::copy(kGate.begin(), kGate.end(), text.begin() + 0x300);
  PointLea(text, 0x300, kFlagAt);
  EXPECT_FALSE(locate_vr(text));
}

TEST(VrPatchTest, RefusesAMissingGetter) {
  std::vector<unsigned char> text = Text();
  text[kGetAt + 30] = 0x00;
  EXPECT_FALSE(locate_vr(text));
}

}
}
