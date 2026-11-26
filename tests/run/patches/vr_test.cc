// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "patches/patches.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <string_view>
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

// VRService's reflection registers IsVRAppBuild: lea rdi, descriptor; lea rsi,
// function; lea rcx, "IsVRAppBuild"; mov r8d, 8; xor edx, edx; call.
const std::vector<unsigned char> kRegister = {0x48, 0x8d, 0x3d, 0, 0, 0, 0, 0x48, 0x8d, 0x35, 0, 0, 0, 0,
                                              0x48, 0x8d, 0x0d, 0, 0, 0, 0, 0x41, 0xb8, 0x08, 0, 0, 0, 0x31, 0xd2};
const std::vector<unsigned char> kReturnsFalse = {0x55, 0x48, 0x89, 0xe5, 0x31, 0xc0, 0x5d, 0xc3};
constexpr std::size_t kRegisterAt = 0x40, kFunctionAt = 0x200, kNameAt = 0x300;

std::vector<unsigned char> AppBuildText(std::string_view name = "IsVRAppBuild") {
  std::vector<unsigned char> text(0x400, 0xcc);
  std::copy(kRegister.begin(), kRegister.end(), text.begin() + kRegisterAt);
  std::copy(kReturnsFalse.begin(), kReturnsFalse.end(), text.begin() + kFunctionAt);
  std::copy(name.begin(), name.end(), text.begin() + kNameAt);
  text[kNameAt + name.size()] = 0;
  PointLea(text, kRegisterAt + 7, kFunctionAt);
  PointLea(text, kRegisterAt + 14, kNameAt);
  return text;
}

TEST(VrPatchTest, FindsIsVrAppBuildThroughItsRegistration) {
  std::vector<unsigned char> text = AppBuildText();
  EXPECT_EQ(locate_vr_app_build(text, text.data() + kNameAt), text.data() + kFunctionAt);
}

TEST(VrPatchTest, RefusesAnIsVrAppBuildThatDoesMoreThanReturnFalse) {
  std::vector<unsigned char> text = AppBuildText();
  text[kFunctionAt + 4] = 0xb0;  // mov al, ...
  EXPECT_EQ(locate_vr_app_build(text, text.data() + kNameAt), nullptr);
}

TEST(VrPatchTest, MapsAPageCloseEnoughForARel32Jump) {
  static const unsigned char here = 0;
  void* page = map_near(&here, 64);
  ASSERT_NE(page, nullptr);
  const auto distance = reinterpret_cast<std::intptr_t>(page) - reinterpret_cast<std::intptr_t>(&here);
  EXPECT_LT(std::abs(distance), std::intptr_t{1} << 31);
}

// A stub that ends right where the eye-target function starts, as in the
// client, then the function setting the valid, controller and ready bytes.
const std::vector<unsigned char> kStubThenEyeTargets = {
    0x55, 0x48, 0x89, 0xe5, 0x5d, 0xc3,
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x48, 0x89, 0x75, 0xc8, 0xb1, 0x01,
    0x88, 0x8f, 0x47, 0x01, 0x00, 0x00, 0x88, 0x8f, 0x94, 0x00, 0x00, 0x00, 0x88, 0x8f, 0x44, 0x01, 0x00, 0x00};
const std::vector<unsigned char> kOtherStub = {0x55, 0x48, 0x89, 0xe5, 0x31, 0xc0, 0x5d, 0xc3};
constexpr std::size_t kStubAt = 0x00, kEyeTargetsAt = 0x06, kOthersAt = 0x100;

struct Vtable {
  std::vector<unsigned char> code = std::vector<unsigned char>(0x400, 0xcc);
  std::vector<std::uintptr_t> slots;
  explicit Vtable(std::size_t eye_targets_slot) {
    std::copy(kStubThenEyeTargets.begin(), kStubThenEyeTargets.end(), code.begin());
    for (std::size_t slot = 0; slot < 42; ++slot) {
      std::copy(kOtherStub.begin(), kOtherStub.end(), code.begin() + static_cast<std::ptrdiff_t>(kOthersAt + slot * 8));
      slots.push_back(Address(kOthersAt + slot * 8));
    }
    slots[eye_targets_slot] = Address(kEyeTargetsAt);
    slots[6] = Address(kStubAt);
  }
  std::uintptr_t Address(std::size_t at) const { return reinterpret_cast<std::uintptr_t>(code.data() + at); }
};

TEST(VrPatchTest, FindsTheEyeTargetSlotWhereverTheBuildPutsIt) {
  for (const std::size_t slot : {std::size_t{0xd0 / 8}, std::size_t{0xe8 / 8}}) {
    const Vtable vtable(slot);
    EXPECT_EQ(find_eye_target_slot(vtable.slots), slot * 8);
  }
}

TEST(VrPatchTest, RefusesNoneOrTwoEyeTargetSlots) {
  Vtable none(0xd0 / 8);
  none.slots[0xd0 / 8] = none.Address(kOthersAt);
  EXPECT_FALSE(find_eye_target_slot(none.slots));
  Vtable two(0xd0 / 8);
  two.slots[0xe8 / 8] = two.Address(kEyeTargetsAt);
  EXPECT_FALSE(find_eye_target_slot(two.slots));
}

}
}
