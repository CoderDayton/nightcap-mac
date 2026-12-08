// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdint>

#include "darwin/foundation/fnd.h"
#include "darwin/objc/objc_runtime.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/systemconfiguration.h"

namespace nightcap::darwin {
namespace {

using objc::Id;

class DarwinSystemConfiguration : public ::testing::Test {
protected:
    void SetUp() override { attach_thread(); }

    template <typename F>
    F symbol(const char* name) {
        const auto address = library_.find(name);
        EXPECT_TRUE(address.has_value()) << name;
        return reinterpret_cast<F>(address.value_or(0));
    }

    // Create and Copy hand the caller the only reference: once the pool drains,
    // the caller's release must be the last. An object also left in the pool
    // is released twice, after the caller has freed it.
    static void ExpectOwned(Id object, void* pool) {
        ASSERT_NE(object, nullptr);
        objc::pool_pop(pool);
        EXPECT_EQ(objc::retain_count(object), 1U);
        objc::release(object);
    }

    loader::HostLibrary library_ = make_systemconfiguration();
};

TEST_F(DarwinSystemConfiguration, CreateAndCopyReturnOwnedObjects) {
    using Create = Id (*)(void*, Id, Id);
    using Copy = Id (*)(Id, Id);

    void* pool = objc::pool_push();
    Id store =
        symbol<Id (*)(void*, Id, void*, const void*)>("_SCDynamicStoreCreate")(nullptr, nullptr, nullptr, nullptr);
    ExpectOwned(store, pool);

    pool = objc::pool_push();
    Id domain = fnd::new_string_utf8("State:");
    Id entity = fnd::new_string_utf8("IPv4");
    Id key = symbol<Create>("_SCDynamicStoreKeyCreateNetworkGlobalEntity")(nullptr, domain, entity);
    EXPECT_EQ(fnd::utf8_of(key), "State:/Network/Global/IPv4");
    ExpectOwned(key, pool);

    pool = objc::pool_push();
    ExpectOwned(symbol<Id (*)(Id)>("_SCDynamicStoreCopyProxies")(nullptr), pool);

    pool = objc::pool_push();
    const std::uint8_t loopback[16] = {16, 2, 0, 0, 127, 0, 0, 1};
    ExpectOwned(
        symbol<Id (*)(void*, const std::uint8_t*)>("_SCNetworkReachabilityCreateWithAddress")(nullptr, loopback), pool);

    pool = objc::pool_push();
    ExpectOwned(symbol<Id (*)(void*, Id, Id)>("_SCPreferencesCreate")(nullptr, nullptr, nullptr), pool);

    // Only with a default route; without one there is no value to copy.
    pool = objc::pool_push();
    Id ipv4 = fnd::new_string_utf8("State:/Network/Global/IPv4");
    if (Id value = symbol<Copy>("_SCDynamicStoreCopyValue")(nullptr, ipv4)) {
        ExpectOwned(value, pool);
    } else {
        objc::pool_pop(pool);
    }

    objc::release(ipv4);
    objc::release(entity);
    objc::release(domain);
}

}  // namespace
}  // namespace nightcap::darwin
