// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include "darwin/foundation/fnd.h"
#include "darwin/objc/objc_runtime.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
void ensure_foundation_defined();
namespace {

using fnd::msg;
using objc::Id;

class DarwinUrlRequest : public ::testing::Test {
protected:
    void SetUp() override {
        attach_thread();
        ensure_foundation_defined();
        pool_ = msg(msg(cls("NSAutoreleasePool"), "alloc"), "init");
    }
    void TearDown() override { msg<void>(pool_, "drain"); }

    static Id cls(const char* name) { return fnd::as_id(objc::class_named(name)); }
    static std::string utf8(Id text) { return text != nullptr ? fnd::utf8_of(text) : std::string(); }

    Id pool_ = nullptr;
};

TEST_F(DarwinUrlRequest, DeniedNetworkFailsLoadsAsOffline) {
    Id url = msg(cls("NSURL"), "URLWithString:", fnd::string_utf8("http://127.0.0.1:1/"));
    Id request = msg(cls("NSURLRequest"), "requestWithURL:", url);
    const auto load = [&] {
        Id response = nullptr;
        Id error = nullptr;
        Id data =
            msg(cls("NSURLConnection"), "sendSynchronousRequest:returningResponse:error:", request, &response, &error);
        EXPECT_EQ(data, nullptr);
        return error != nullptr ? msg<std::int64_t>(error, "code") : 0;
    };
    set_network_denied(true);
    EXPECT_EQ(load(), -1009);  // NSURLErrorNotConnectedToInternet
    set_network_denied(false);
    EXPECT_NE(load(), -1009);
}

// The client builds its join requests this way after a web view hands it a link.
TEST_F(DarwinUrlRequest, APlainInitRequestTakesAUrlMethodAndHeaders) {
    Id request = msg(msg(cls("NSMutableURLRequest"), "alloc"), "init");
    ASSERT_NE(request, nullptr);
    EXPECT_EQ(msg(request, "URL"), nullptr);
    EXPECT_EQ(utf8(msg(request, "HTTPMethod")), "GET");

    Id url = msg(cls("NSURL"), "URLWithString:", fnd::string_utf8("https://apis.roblox.com/x"));
    msg<void>(request, "setURL:", url);
    msg<void>(request, "setHTTPMethod:", fnd::string_utf8("POST"));
    msg<void>(request, "setValue:forHTTPHeaderField:", fnd::string_utf8("1"), fnd::string_utf8("X-One"));
    EXPECT_EQ(utf8(msg(msg(request, "URL"), "absoluteString")), "https://apis.roblox.com/x");
    EXPECT_EQ(utf8(msg(request, "HTTPMethod")), "POST");
    EXPECT_EQ(utf8(msg(request, "valueForHTTPHeaderField:", fnd::string_utf8("x-one"))), "1");
    objc::release(request);

    Id fresh = msg(cls("NSURLRequest"), "new");
    EXPECT_EQ(utf8(msg(fresh, "HTTPMethod")), "GET");
    objc::release(fresh);
}

TEST_F(DarwinUrlRequest, ABodyStreamAndABodyReplaceEachOther) {
    Id request = msg(msg(cls("NSMutableURLRequest"), "alloc"), "init");
    Id stream = msg(msg(cls("NSInputStream"), "alloc"), "init");
    Id data = msg(cls("NSData"), "dataWithBytes:length:", static_cast<const void*>("hi"), std::uint64_t{2});
    msg<void>(request, "setHTTPBody:", data);
    msg<void>(request, "setHTTPBodyStream:", stream);
    EXPECT_EQ(msg(request, "HTTPBodyStream"), stream);
    EXPECT_EQ(msg(request, "HTTPBody"), nullptr);

    Id copy = msg(request, "mutableCopy");
    EXPECT_EQ(msg(copy, "HTTPBodyStream"), stream);
    objc::release(copy);

    msg<void>(request, "setHTTPBody:", data);
    EXPECT_EQ(msg(request, "HTTPBodyStream"), nullptr);
    EXPECT_EQ(msg(request, "HTTPBody"), data);
    objc::release(request);
    objc::release(stream);
}

// copy and mutableCopy hand the caller the only reference, as ARC expects; none goes to the pool.
TEST_F(DarwinUrlRequest, CopiesBelongToTheCallerAlone) {
    Id request = msg(msg(cls("NSMutableURLRequest"), "alloc"), "init");
    for (const char* selector : {"copy", "mutableCopy"}) {
        Id pool = msg(msg(cls("NSAutoreleasePool"), "alloc"), "init");
        Id copy = msg(request, selector);
        objc::retain(copy);
        msg<void>(pool, "drain");
        const std::uint32_t count = objc::retain_count(copy);
        EXPECT_EQ(count, 2U) << selector;
        for (std::uint32_t i = 0; i < count; ++i) objc::release(copy);
    }
    objc::release(request);
}

}
}
