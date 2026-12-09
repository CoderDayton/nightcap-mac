// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "patches/patches.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>

namespace nightcap::run {
namespace {

// One buffer stands in for the client: code, then strings, the flag table and
// the allowlist flag's value, so every RIP-relative offset reaches.
constexpr std::size_t kTextSize = 0x1000, kStringsAt = 0x1000, kTableAt = 0x1100, kValueAt = 0x1200;
// The function reading the allowlist starts at 0 and the next one at
// kNextFunctionAt. In the client a lookup also comes before the read.
constexpr std::size_t kFirstLookupAt = 0x40, kReadAt = 0x80, kSecondLookupAt = 0x100, kNextFunctionAt = 0x400,
                      kRegisterAt = 0x600, kFindAt = 0x800;

// Up to 0.747 a flag is registered by code rather than by a table entry.
enum class Registered { kInTable, kInCode };

class FakeClient {
public:
    explicit FakeClient(std::string_view flag = "AllowedPublicFlags", Registered registered = Registered::kInTable)
        : image_(0x1300, 0xcc) {
        for (const std::size_t function : {std::size_t{0}, kNextFunctionAt, kFindAt}) Put(function, kPrologue);
        Put(kReadAt, {0x0f, 0xb6, 0x05});  // movzbl value(%rip), %eax
        PointAt(kReadAt + 3, kValueAt);
        Lookup(kFirstLookupAt);
        Lookup(kSecondLookupAt);

        std::memset(&image_[kStringsAt], 0, kTableAt - kStringsAt);
        const std::string_view other = "Other";
        std::memcpy(&image_[kStringsAt], other.data(), other.size());
        const std::size_t name_at = kStringsAt + 0x20;
        std::memcpy(&image_[name_at], flag.data(), flag.size());
        Entry(kTableAt, kStringsAt, other.size(), kValueAt + 0x40);
        if (registered == Registered::kInTable) {
            Entry(kTableAt + 32, name_at, flag.size(), kValueAt);
        } else {
            Put(kRegisterAt, {0x48, 0x8d, 0x3d, 0, 0, 0, 0, 0x48, 0x8d, 0x35});  // lea rdi, name; lea rsi, value
            PointAt(kRegisterAt + 3, name_at);
            PointAt(kRegisterAt + 10, kValueAt);
        }
    }

    // call find; test rax, rax; je +4; mov byte [rax + allowed], 1
    void Lookup(std::size_t at, std::size_t find = kFindAt, unsigned char allowed = 0x10) {
        Put(at, {0xe8, 0, 0, 0, 0, 0x48, 0x85, 0xc0, 0x74, 0x04, 0xc6, 0x40, allowed, 0x01});
        PointAt(at + 1, find);
    }
    void Erase(std::size_t at) { std::memset(&image_[at], 0xcc, 14); }

    std::optional<SettingsLookups> Locate() {
        return locate_client_settings({image_.data(), kTextSize}, {&image_[kStringsAt], kTableAt - kStringsAt},
                                      {&image_[kTableAt], kValueAt - kTableAt});
    }
    unsigned char* at(std::size_t offset) { return &image_[offset]; }

private:
    static constexpr std::initializer_list<unsigned char> kPrologue = {0x55, 0x48, 0x89, 0xe5};

    void Put(std::size_t at, std::initializer_list<unsigned char> bytes) {
        std::copy(bytes.begin(), bytes.end(), image_.begin() + static_cast<std::ptrdiff_t>(at));
    }
    void PointAt(std::size_t operand, std::size_t target) {
        const auto offset =
            static_cast<std::int32_t>(static_cast<std::int64_t>(target) - static_cast<std::int64_t>(operand + 4));
        std::memcpy(&image_[operand], &offset, sizeof offset);
    }
    void Entry(std::size_t at, std::size_t name, std::uint64_t size, std::size_t value) {
        const auto name_address = reinterpret_cast<std::uintptr_t>(&image_[name]);
        const auto value_address = reinterpret_cast<std::uintptr_t>(&image_[value]);
        std::memcpy(&image_[at], &name_address, 8);
        std::memcpy(&image_[at + 8], &size, 8);
        std::memcpy(&image_[at + 16], &value_address, 8);
        std::memset(&image_[at + 24], 0, 8);
    }

    std::vector<unsigned char> image_;
};

TEST(ClientSettingsTest, FindsEveryLookupInTheFunctionThatReadsTheAllowlist) {
    FakeClient client;
    const auto sites = client.Locate();
    ASSERT_TRUE(sites);
    EXPECT_EQ(sites->calls, (std::vector<unsigned char*>{client.at(kFirstLookupAt), client.at(kSecondLookupAt)}));
    EXPECT_EQ(sites->find, client.at(kFindAt));
    EXPECT_EQ(sites->allowed_offset, 0x10u);
}

TEST(ClientSettingsTest, TakesTheAllowedOffsetFromTheClientsCode) {
    FakeClient client;
    client.Lookup(kFirstLookupAt, kFindAt, 0x18);
    client.Lookup(kSecondLookupAt, kFindAt, 0x18);
    const auto sites = client.Locate();
    ASSERT_TRUE(sites);
    EXPECT_EQ(sites->allowed_offset, 0x18u);
}

TEST(ClientSettingsTest, LeavesLookupsInOtherFunctionsAlone) {
    FakeClient client;
    client.Lookup(kNextFunctionAt + 0x40, kFindAt + 0x10, 0x20);
    const auto sites = client.Locate();
    ASSERT_TRUE(sites);
    EXPECT_EQ(sites->calls.size(), 2u);
}

TEST(ClientSettingsTest, RefusesLookupsThatMarkDifferentFields) {
    FakeClient client;
    client.Lookup(kSecondLookupAt, kFindAt, 0x18);
    EXPECT_FALSE(client.Locate());
}

TEST(ClientSettingsTest, RefusesLookupsToDifferentFunctions) {
    FakeClient client;
    client.Lookup(kSecondLookupAt, kFindAt + 0x10);
    EXPECT_FALSE(client.Locate());
}

TEST(ClientSettingsTest, NeedsALookup) {
    FakeClient client;
    client.Erase(kFirstLookupAt);
    client.Erase(kSecondLookupAt);
    EXPECT_FALSE(client.Locate());
}

TEST(ClientSettingsTest, FindsAnAllowlistFlagRegisteredInCode) {
    FakeClient client("AllowedPublicFlags", Registered::kInCode);
    const auto sites = client.Locate();
    ASSERT_TRUE(sites);
    EXPECT_EQ(sites->calls.size(), 2u);
}

TEST(ClientSettingsTest, NeedsTheAllowlistFlag) {
    FakeClient client("AllowedPrivateFlags");
    EXPECT_FALSE(client.Locate());
}

}
}
