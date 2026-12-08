// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "patches/patches.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

namespace nightcap::run {
namespace {

// 0.748's bytes, call targets and branches made local.
const std::vector<unsigned char> kBack = {
    0x55, 0x48, 0x89, 0xe5, 0x53, 0x48, 0x83, 0xec, 0x18, 0x48, 0x89, 0xfb, 0x0f, 0x57, 0xc0, 0x0f, 0x29,
    0x45, 0xe0, 0x48, 0x8b, 0x7f, 0x08, 0x48, 0x85, 0xff, 0x74, 0x39, 0xe8, 0x00, 0x00, 0x00, 0x00, 0x48,
    0x89, 0x45, 0xe8, 0x48, 0x85, 0xc0, 0x74, 0x2b, 0x48, 0x8b, 0x3b, 0x48, 0x89, 0x7d, 0xe0, 0x48, 0x85,
    0xff, 0x74, 0x1f, 0x48, 0x81, 0xc7, 0xf0, 0x01, 0x00, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0x48, 0x85,
    0xc0, 0x74, 0x0e, 0x48, 0x05, 0xa0, 0x01, 0x00, 0x00, 0x48, 0x89, 0xc7, 0xe8, 0x00, 0x00, 0x00, 0x00};
const std::vector<unsigned char> kBridge = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53, 0x89, 0xfb, 0x8a, 0x05, 0x00, 0x00, 0x00, 0x00, 0x84, 0xc0,
    0x74, 0x24, 0x8a, 0x05, 0x00, 0x00, 0x00, 0x00, 0x84, 0xc0, 0x74, 0x61, 0x83, 0xfb, 0x03, 0x48, 0x8d,
    0x0d, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8d, 0x05, 0x00, 0x00, 0x00, 0x00, 0x48, 0x0f, 0x44, 0xc1};
const std::vector<unsigned char> kLock = {0x49, 0x8b, 0xbf, 0x78, 0x13, 0x00, 0x00, 0x48, 0x85, 0xff, 0x0f,
                                          0x84, 0x00, 0x00, 0x00, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0x48,
                                          0x89, 0x45, 0x98, 0x48, 0x85, 0xc0, 0x0f, 0x84, 0x00, 0x00, 0x00,
                                          0x00, 0x48, 0x89, 0xc3, 0x4d, 0x8b, 0xa7, 0x70, 0x13, 0x00, 0x00};
const std::vector<unsigned char> kSubmit = {0xbe, 0x38, 0x00, 0x00, 0x00, 0xba, 0x08, 0x00, 0x00, 0x00, 0xe8, 0x00,
                                            0x00, 0x00, 0x00, 0x48, 0x8d, 0xb5, 0x70, 0xff, 0xff, 0xff, 0x4c, 0x89,
                                            0xe7, 0xba, 0x01, 0x00, 0x00, 0x00, 0xe8, 0x00, 0x00, 0x00, 0x00, 0x48,
                                            0x8d, 0xbd, 0x70, 0xff, 0xff, 0xff, 0xe8, 0x00, 0x00, 0x00, 0x00};

constexpr std::size_t kTextSize = 0x1000;
constexpr char kSignalName[] = "ShowLeaveConfirmation";

struct ClientImage {
    std::vector<unsigned char> bytes = std::vector<unsigned char>(kTextSize + 0x40, 0x90);
    std::span<unsigned char> text{bytes.data(), kTextSize};
    std::span<unsigned char> strings{bytes.data() + kTextSize, 0x40};
    std::size_t back = 0x40, bridge = 0x100, lock = 0x200, submit = 0x29f, registration = 0x300;
    std::size_t make = 0x800, run = 0x900, free = 0xa00, name = kTextSize + 1;

    ClientImage() {
        Place(back, kBack);
        Place(bridge, kBridge);
        Place(lock, kLock);
        Place(submit, kSubmit);
        Call(submit + 10, make);
        Call(submit + 30, run);
        Call(submit + 42, free);
        bytes[kTextSize] = 0;
        std::memcpy(&bytes[name], kSignalName, sizeof kSignalName);
        // lea rdi, descriptor; lea rdx, name; mov esi, offset
        Place(registration, {0x48, 0x8d, 0x3d, 0, 0, 0, 0, 0x48, 0x8d, 0x15, 0, 0, 0, 0, 0xbe, 0, 0, 0, 0});
        const auto rel = static_cast<std::int32_t>(name - (registration + 14));
        std::memcpy(&bytes[registration + 10], &rel, sizeof rel);
        Register(0x1a0);
    }
    void Register(std::uint32_t offset) { std::memcpy(&bytes[registration + 15], &offset, sizeof offset); }
    void Fire(std::uint32_t offset) { std::memcpy(&bytes[back + 73], &offset, sizeof offset); }
    std::optional<BackButtonSites> Locate() { return locate_back_button(text, strings); }
    void Place(std::size_t at, const std::vector<unsigned char>& code) {
        std::memcpy(&bytes[at], code.data(), code.size());
    }
    void Call(std::size_t at, std::size_t target) {
        const auto rel = static_cast<std::int32_t>(target - (at + 5));
        std::memcpy(&bytes[at + 1], &rel, sizeof rel);
    }
};

TEST(LocateBackButton, FindsBackAndHowTheBridgeRunsATask) {
    ClientImage image;
    const auto sites = image.Locate();
    ASSERT_TRUE(sites.has_value());
    EXPECT_EQ(sites->back, &image.text[image.back]);
    EXPECT_EQ(sites->input_bridge, &image.text[image.bridge]);
    EXPECT_EQ(sites->make_task, &image.text[image.make]);
    EXPECT_EQ(sites->submit_task, &image.text[image.run]);
    EXPECT_EQ(sites->free_task, &image.text[image.free]);
    EXPECT_EQ(sites->data_model, 0x1370u);
}

TEST(LocateBackButton, TakesTheSignalWhereTheClientRegistersIt) {
    ClientImage image;
    image.Register(0x1a8);
    image.Fire(0x1a8);
    EXPECT_TRUE(image.Locate().has_value()) << "0.749 moved it from 0x1a0";
}

TEST(LocateBackButton, RefusesAControlBlockThatIsNotBesideTheObject) {
    ClientImage image;
    image.bytes[image.lock + 3] = 0x80;
    EXPECT_FALSE(image.Locate().has_value());
}

TEST(LocateBackButton, RefusesALockTooFarFromTheTask) {
    ClientImage image;
    image.Place(image.lock, std::vector<unsigned char>(kLock.size(), 0x90));
    image.Place(0x150, kLock);
    EXPECT_FALSE(image.Locate().has_value());
}

TEST(LocateBackButton, RefusesABackThatFiresAnotherSignal) {
    ClientImage image;
    image.Fire(0x1a8);
    EXPECT_FALSE(image.Locate().has_value());
}

}
}
