// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>

#include "foundation/fnd.h"
#include "nightcap/darwin/carbon.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/systemconfiguration.h"
#include "nightcap/darwin/usr_libs.h"

namespace nightcap::darwin {
namespace {

template <typename F>
F host(const loader::HostLibrary& library, const char* name) {
    const auto address = library.find(name);
    return address ? reinterpret_cast<F>(*address) : nullptr;
}

TEST(DarwinIconv, ConvertsUtf8ToUtf16) {
    const loader::HostLibrary iconv = make_libiconv();
    const auto open = host<void* (*)(const char*, const char*)>(iconv, "_iconv_open");
    const auto convert = host<std::size_t (*)(void*, char**, std::size_t*, char**, std::size_t*)>(iconv, "_iconv");
    const auto close = host<int (*)(void*)>(iconv, "_iconv_close");
    void* cd = open("UTF-16LE", "UTF-8");
    ASSERT_NE(cd, reinterpret_cast<void*>(-1));
    char text[] = "h\xc3\xa9";
    char out[8] = {};
    char* in = text;
    char* to = out;
    std::size_t in_left = 3;
    std::size_t out_left = sizeof out;
    ASSERT_EQ(convert(cd, &in, &in_left, &to, &out_left), 0U);
    EXPECT_EQ(sizeof out - out_left, 4U);
    EXPECT_EQ(std::memcmp(out, "h\0\xe9\0", 4), 0);
    EXPECT_EQ(close(cd), 0);
    EXPECT_EQ(open("NO-SUCH-CODESET", "UTF-8"), reinterpret_cast<void*>(-1));
}

TEST(DarwinResolver, ServersComeBackInDarwinSockaddrs) {
    std::ifstream conf("/etc/resolv.conf");
    std::string line;
    bool any = false;
    while (std::getline(conf, line)) any = any || line.rfind("nameserver", 0) == 0;
    if (!any) GTEST_SKIP() << "no name servers in /etc/resolv.conf";

    const loader::HostLibrary resolv = make_libresolv();
    alignas(8) std::uint8_t state[1024] = {};
    ASSERT_EQ(host<int (*)(void*)>(resolv, "_res_9_ninit")(state), 0);
    alignas(8) std::uint8_t servers[3][128] = {};
    const int count = host<int (*)(void*, void*, int)>(resolv, "_res_9_getservers")(state, servers, 3);
    ASSERT_GT(count, 0);
    EXPECT_TRUE((servers[0][0] == 16 && servers[0][1] == 2) || (servers[0][0] == 28 && servers[0][1] == 30));
    EXPECT_EQ(servers[0][2], 0);
    EXPECT_EQ(servers[0][3], 53);
    host<void (*)(void*)>(resolv, "_res_9_ndestroy")(state);
}

TEST(DarwinGss, ReportsItselfUnavailableWithClearedOutputs) {
    const loader::HostLibrary gss = make_gss();
    struct Buffer {
        std::size_t length;
        void* value;
    };
    std::uint32_t minor = 7;
    void* name = &minor;
    Buffer input{4, const_cast<char*>("HTTP")};
    EXPECT_EQ(host<std::uint32_t (*)(std::uint32_t*, Buffer*, void*, void**)>(gss, "_gss_import_name")(&minor, &input,
                                                                                                       nullptr, &name),
              16u << 16);
    EXPECT_EQ(minor, 0U);
    EXPECT_EQ(name, nullptr);

    Buffer text{};
    std::uint32_t more = 1;
    ASSERT_EQ(host<std::uint32_t (*)(std::uint32_t*, std::uint32_t, int, void*, std::uint32_t*, Buffer*)>(
                  gss, "_gss_display_status")(&minor, 16u << 16, 1, nullptr, &more, &text),
              0U);
    EXPECT_EQ(more, 0U);
    EXPECT_EQ(std::string(static_cast<char*>(text.value), text.length), "Kerberos is not available");
    EXPECT_EQ(host<std::uint32_t (*)(std::uint32_t*, Buffer*)>(gss, "_gss_release_buffer")(&minor, &text), 0U);
    EXPECT_EQ(text.value, nullptr);
}

TEST(DarwinHITheme, WindowShapeIsTheContentRect) {
    attach_thread();
    make_foundation();
    const loader::HostLibrary carbon = make_carbon();
    struct Rect {
        double x, y, width, height;
    };
    const Rect content{10, 20, 300, 200};
    void* shape = nullptr;
    ASSERT_EQ(host<std::int32_t (*)(const Rect*, const void*, std::uint16_t, void**)>(carbon, "_HIThemeGetWindowShape")(
                  &content, nullptr, 32, &shape),
              0);
    Rect bounds{};
    host<Rect* (*)(void*, Rect*)>(make_applicationservices(), "_HIShapeGetBounds")(shape, &bounds);
    EXPECT_EQ(bounds.x, 10);
    EXPECT_EQ(bounds.width, 300);
    EXPECT_EQ(bounds.height, 200);
    objc::release(static_cast<fnd::Id>(shape));
}

int g_pac_calls = 0;
bool g_pac_error = false;

TEST(DarwinCFNetwork, ProxyAutoConfigurationFailsWhenTheLoopRuns) {
    attach_thread();
    make_foundation();
    const loader::HostLibrary cfnetwork = make_cfnetwork();
    struct ClientContext {
        long version;
        void* info;
        void* retain;
        void* release;
        void* describe;
    } context{0, &g_pac_calls, nullptr, nullptr, nullptr};
    using Callback = void (*)(void*, void*, void*);
    const Callback callback = [](void* client, void* proxies, void* error) {
        ++*static_cast<int*>(client);
        g_pac_error = proxies == nullptr && error != nullptr;
    };
    fnd::Id source = host<fnd::Id (*)(void*, void*, Callback, ClientContext*)>(
        cfnetwork, "_CFNetworkExecuteProxyAutoConfigurationURL")(nullptr, nullptr, callback, &context);
    ASSERT_NE(source, nullptr);
    fnd::Id loop = fnd::runloop_current();
    fnd::runloop_add_source(loop, source);
    fnd::runloop_run(loop, 1.0, true);
    EXPECT_EQ(g_pac_calls, 1);
    EXPECT_TRUE(g_pac_error);
    objc::release(source);
}

}  // namespace
}  // namespace nightcap::darwin
