// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "patches/patches.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>

namespace nightcap::run {
namespace {

// VRService's reflection registers IsVRAppBuild: lea rdi, descriptor; lea rsi,
// function; lea rcx, "IsVRAppBuild"; mov r8d, 8; xor edx, edx; call.
const std::vector<unsigned char> kRegister = {0x48, 0x8d, 0x3d, 0, 0, 0, 0,    0x48, 0x8d, 0x35, 0, 0, 0,    0,   0x48,
                                              0x8d, 0x0d, 0,    0, 0, 0, 0x41, 0xb8, 0x08, 0,    0, 0, 0x31, 0xd2};
const std::vector<unsigned char> kReturnsFalse = {0x55, 0x48, 0x89, 0xe5, 0x31, 0xc0, 0x5d, 0xc3};
constexpr std::size_t kRegisterAt = 0x40, kFunctionAt = 0x200, kNameAt = 0x300;

void PointLea(std::vector<unsigned char>& text, std::size_t lea, std::size_t target) {
    const auto offset =
        static_cast<std::int32_t>(static_cast<std::int64_t>(target) - static_cast<std::int64_t>(lea + 7));
    std::memcpy(&text[lea + 3], &offset, sizeof offset);
}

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

TEST(VrAppPatchTest, FindsIsVrAppBuildThroughItsRegistration) {
    std::vector<unsigned char> text = AppBuildText();
    EXPECT_EQ(locate_vr_app_build(text, text.data() + kNameAt), text.data() + kFunctionAt);
}

TEST(VrAppPatchTest, RefusesAnIsVrAppBuildThatDoesMoreThanReturnFalse) {
    std::vector<unsigned char> text = AppBuildText();
    text[kFunctionAt + 4] = 0xb0;  // mov al, ...
    EXPECT_EQ(locate_vr_app_build(text, text.data() + kNameAt), nullptr);
}

// 0.749 stores the function in the descriptor after its constructor: lea rdx,
// "IsVRAppBuild"; mov ecx, 8; mov rsi, rax; call; mov [descriptor], rbx;
// lea rdi, descriptor; lea rax, function; mov [descriptor + 0xa8], rax.
const std::vector<unsigned char> kStoredRegister = {0x48, 0x8d, 0x15, 0,    0,    0, 0, 0xb9, 0x08, 0,    0,    0, 0x48,
                                                    0x89, 0xc6, 0xe8, 0,    0,    0, 0, 0x48, 0x89, 0x1d, 0,    0, 0,
                                                    0,    0x48, 0x8d, 0x3d, 0,    0, 0, 0,    0x48, 0x8d, 0x05, 0, 0,
                                                    0,    0,    0x48, 0x89, 0x05, 0, 0, 0,    0};
constexpr std::size_t kStoredNameLea = 0, kStoredFunctionLea = 34;

std::vector<unsigned char> StoredAppBuildText() {
    std::vector<unsigned char> text(0x400, 0xcc);
    std::copy(kStoredRegister.begin(), kStoredRegister.end(), text.begin() + kRegisterAt);
    std::copy(kReturnsFalse.begin(), kReturnsFalse.end(), text.begin() + kFunctionAt);
    const std::string_view name = "IsVRAppBuild";
    std::copy(name.begin(), name.end(), text.begin() + kNameAt);
    text[kNameAt + name.size()] = 0;
    PointLea(text, kRegisterAt + kStoredNameLea, kNameAt);
    PointLea(text, kRegisterAt + kStoredFunctionLea, kFunctionAt);
    return text;
}

TEST(VrAppPatchTest, FindsIsVrAppBuildStoredInItsDescriptor) {
    std::vector<unsigned char> text = StoredAppBuildText();
    EXPECT_EQ(locate_vr_app_build(text, text.data() + kNameAt), text.data() + kFunctionAt);
}

TEST(VrAppPatchTest, RefusesAStoredIsVrAppBuildThatDoesMoreThanReturnFalse) {
    std::vector<unsigned char> text = StoredAppBuildText();
    text[kFunctionAt + 4] = 0xb0;
    EXPECT_EQ(locate_vr_app_build(text, text.data() + kNameAt), nullptr);
}

}
}
