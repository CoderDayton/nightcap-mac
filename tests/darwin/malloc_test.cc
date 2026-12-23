// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "foundation/fnd.h"
#include "nightcap/darwin/foundation.h"
#include "objc/objc_runtime.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;
using Zone = void;

enum Count { kMalloc, kFree, kBatchMalloc, kBatchFree, kForceLock, kForceUnlock, kReinitLock, kCheck, kPrint, kLog };

class DarwinMalloc : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = load_probe("malloc_probe"); }

    template <typename F>
    static F fn(const char* name) {
        return probe<F>(linker_, name);
    }

    static Zone* zone(const char* name) { return fn<Zone* (*)()>(name)(); }
    static Zone* default_zone() { return zone("_probe_default_zone"); }
    static Zone* custom_zone() { return zone("_probe_custom_zone"); }
    static Zone* minimal_zone() { return zone("_probe_minimal_zone"); }
    static Zone* from_ptr(const void* p) { return fn<Zone* (*)(const void*)>("_probe_from_ptr")(p); }
    static void reg(Zone* z) { fn<void (*)(Zone*)>("_probe_register")(z); }
    static void unreg(Zone* z) { fn<void (*)(Zone*)>("_probe_unregister")(z); }
    static void* zmalloc(Zone* z, std::size_t n) {
        return fn<void* (*)(Zone*, std::size_t)>("_probe_zone_malloc")(z, n);
    }
    static void zfree(Zone* z, void* p) { fn<void (*)(Zone*, void*)>("_probe_zone_free")(z, p); }
    static int count(Count which) { return fn<int (*)(int)>("_probe_count")(which); }
    static void reset_counts() { fn<void (*)()>("_probe_reset_counts")(); }

    static std::vector<Zone*> all_zones() {
        std::uintptr_t* addresses = nullptr;
        unsigned n = 0;
        EXPECT_EQ(fn<int (*)(std::uintptr_t**, unsigned*)>("_probe_all_zones")(&addresses, &n), 0);
        std::vector<Zone*> out;
        for (unsigned i = 0; i < n; ++i) out.push_back(reinterpret_cast<Zone*>(addresses[i]));
        return out;
    }

    static bool registered(Zone* z) {
        for (Zone* each : all_zones()) {
            if (each == z) return true;
        }
        return false;
    }

    template <typename F>
    static std::string capture_stderr(F f) {
        int pipe_fds[2];
        EXPECT_EQ(pipe(pipe_fds), 0);
        const int saved = dup(STDERR_FILENO);
        dup2(pipe_fds[1], STDERR_FILENO);
        f();
        dup2(saved, STDERR_FILENO);
        close(saved);
        close(pipe_fds[1]);
        std::string out;
        char buffer[512];
        for (ssize_t n; (n = read(pipe_fds[0], buffer, sizeof buffer)) > 0;)
            out.append(buffer, static_cast<std::size_t>(n));
        close(pipe_fds[0]);
        return out;
    }

    static loader::Linker* linker_;
};

loader::Linker* DarwinMalloc::linker_ = nullptr;

TEST_F(DarwinMalloc, DefaultZoneIsHostMalloc) {
    Zone* def = default_zone();
    ASSERT_NE(def, nullptr);
    EXPECT_STREQ(fn<const char* (*)(Zone*)>("_probe_get_name")(def), "DefaultMallocZone");
    ASSERT_FALSE(all_zones().empty());
    EXPECT_EQ(all_zones().front(), def) << "registered first, like Darwin's";

    auto* p = static_cast<unsigned char*>(zmalloc(def, 100));
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(from_ptr(p), def);
    std::memset(p, 0x5a, 100);
    p = static_cast<unsigned char*>(fn<void* (*)(Zone*, void*, std::size_t)>("_probe_zone_realloc")(def, p, 4000));
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p[99], 0x5a);
    zfree(def, p);

    auto* zeroed =
        static_cast<unsigned char*>(fn<void* (*)(Zone*, std::size_t, std::size_t)>("_probe_zone_calloc")(def, 8, 32));
    ASSERT_NE(zeroed, nullptr);
    for (int i = 0; i < 256; ++i) ASSERT_EQ(zeroed[i], 0);
    zfree(def, zeroed);
    EXPECT_EQ(fn<void* (*)(Zone*, std::size_t, std::size_t)>("_probe_zone_calloc")(def, SIZE_MAX / 2, 4), nullptr)
        << "an overflowing count fails";
    EXPECT_EQ(zmalloc(def, SIZE_MAX - 100), nullptr) << "past MALLOC_ABSOLUTE_MAX_SIZE";

    const auto memalign = fn<void* (*)(Zone*, std::size_t, std::size_t)>("_probe_zone_memalign");
    void* aligned = memalign(def, 256, 40);
    ASSERT_NE(aligned, nullptr);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(aligned) % 256, 0u);
    zfree(def, aligned);
    EXPECT_EQ(memalign(def, 24, 40), nullptr) << "not a power of two";
    EXPECT_EQ(memalign(def, 4, 40), nullptr) << "below pointer size";

    void* page = fn<void* (*)(Zone*, std::size_t)>("_probe_zone_valloc")(def, 10);
    ASSERT_NE(page, nullptr);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(page) % 4096, 0u);
    zfree(def, page);
    zfree(def, nullptr);

    // Plain malloc is the default zone's allocator.
    void* plain = fn<void* (*)(std::size_t)>("_probe_malloc")(48);
    EXPECT_EQ(from_ptr(plain), def);
    fn<void (*)(void*)>("_probe_free")(plain);
    EXPECT_EQ(from_ptr(nullptr), nullptr);
    alignas(16) char stack[32];
    EXPECT_EQ(from_ptr(stack + 3), nullptr) << "host zones only take 16-byte aligned pointers";
}

TEST_F(DarwinMalloc, MimallocRegistrationSequence) {
    Zone* def = default_zone();
    Zone* custom = custom_zone();
    Zone* purgeable = zone("_probe_purgeable_zone");
    EXPECT_NE(purgeable, def);
    EXPECT_STREQ(fn<const char* (*)(Zone*)>("_probe_get_name")(purgeable), "DefaultPurgeableMallocZone");
    reset_counts();
    fn<void (*)()>("_probe_mimalloc_sequence")();
    EXPECT_EQ(all_zones(), (std::vector<Zone*>{custom, def, purgeable})) << "mimalloc's zone ends up first";
    EXPECT_EQ(default_zone(), def) << "the default zone stays the one malloc uses";

    void* mine = zmalloc(custom, 24);
    ASSERT_NE(mine, nullptr);
    EXPECT_EQ(count(kMalloc), 1);
    EXPECT_EQ(from_ptr(mine), custom);
    void* host = zmalloc(def, 24);
    EXPECT_EQ(from_ptr(host), def) << "the custom zone disclaims it, so the host zones take it";
    zfree(def, host);
    zfree(custom, mine);
    EXPECT_EQ(count(kFree), 1);
    fn<void (*)(void*)>("_probe_free")(zmalloc(custom, 24));
    EXPECT_EQ(count(kFree), 2) << "plain free hands a client zone's pointer back to that zone";

    void* batch[4] = {};
    ASSERT_EQ(fn<unsigned (*)(Zone*, std::size_t, void**, unsigned)>("_probe_batch_malloc")(custom, 16, batch, 4), 4u);
    for (void* p : batch) EXPECT_EQ(from_ptr(p), custom);
    fn<void (*)(Zone*, void**, unsigned)>("_probe_batch_free")(custom, batch, 4);
    EXPECT_EQ(count(kBatchMalloc), 1);
    EXPECT_EQ(count(kBatchFree), 1);
    for (void* p : batch) EXPECT_NE(from_ptr(p), custom) << "a freed slot has size 0";

    // A version-0 zone: no batch members, no memalign.
    Zone* minimal = minimal_zone();
    reg(minimal);
    void* out[2] = {};
    EXPECT_EQ(fn<unsigned (*)(Zone*, std::size_t, void**, unsigned)>("_probe_batch_malloc")(minimal, 16, out, 2), 0u);
    out[0] = zmalloc(minimal, 8);
    out[1] = zmalloc(minimal, 8);
    const int frees = count(kFree);
    fn<void (*)(Zone*, void**, unsigned)>("_probe_batch_free")(minimal, out, 2);
    EXPECT_EQ(count(kFree), frees + 2) << "batch_free falls back to free";
    EXPECT_EQ(fn<void* (*)(Zone*, std::size_t, std::size_t)>("_probe_zone_memalign")(minimal, 16, 8), nullptr);
    unreg(minimal);

    unreg(custom);
    EXPECT_EQ(all_zones(), (std::vector<Zone*>{def, purgeable}));
}

TEST_F(DarwinMalloc, RegistryRefusesDuplicatesAndStrangers) {
    const std::vector<Zone*> before = all_zones();
    const std::string out = capture_stderr([&] {
        reg(default_zone());
        unreg(minimal_zone());
    });
    EXPECT_EQ(all_zones(), before);
    EXPECT_NE(out.find("registered twice"), std::string::npos) << out;
    EXPECT_NE(out.find("not registered"), std::string::npos) << out;
}

TEST_F(DarwinMalloc, CreatedZonesAndNames) {
    Zone* made = zone("_probe_create_zone");
    ASSERT_NE(made, nullptr);
    EXPECT_TRUE(registered(made));
    const auto get_name = fn<const char* (*)(Zone*)>("_probe_get_name");
    const auto set_name = fn<void (*)(Zone*, const char*)>("_probe_set_name");
    EXPECT_EQ(get_name(made), nullptr);
    set_name(made, "made");
    EXPECT_STREQ(get_name(made), "made");
    set_name(made, "again");
    EXPECT_STREQ(get_name(made), "again");

    void* p = zmalloc(made, 10);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(from_ptr(p), default_zone()) << "host-backed zones share one allocator; the first answers";
    fn<void (*)(Zone*)>("_probe_destroy_zone")(made);
    EXPECT_FALSE(registered(made));
    zfree(default_zone(), p);

    // A static name is replaced, never freed.
    Zone* custom = custom_zone();
    set_name(custom, "renamed");
    EXPECT_STREQ(get_name(custom), "renamed");
    set_name(custom, "probe");
}

TEST_F(DarwinMalloc, IntrospectionAndForkHooks) {
    Zone* custom = custom_zone();
    reg(custom);
    reset_counts();
    EXPECT_EQ(fn<int (*)(Zone*)>("_probe_check")(nullptr), 1);
    EXPECT_EQ(count(kCheck), 1) << "a null zone checks every zone";
    fn<void (*)(Zone*)>("_probe_print")(custom);
    EXPECT_EQ(count(kPrint), 1);
    fn<void (*)(Zone*, void*)>("_probe_log")(nullptr, nullptr);
    EXPECT_EQ(count(kLog), 1);

    fn<void (*)()>("_probe_fork_prepare")();
    EXPECT_EQ(count(kForceLock), 1);
    fn<void (*)()>("_probe_fork_parent")();
    EXPECT_EQ(count(kForceUnlock), 1);
    fn<void (*)()>("_probe_fork_prepare")();
    fn<void (*)()>("_probe_fork_child")();
    EXPECT_EQ(count(kReinitLock), 1) << "version 9 and later reinitialize in the child";
    EXPECT_EQ(count(kForceUnlock), 1);
    unreg(custom);
    EXPECT_FALSE(registered(custom)) << "the registry lock was released";

    EXPECT_EQ(fn<int (*)()>("_probe_jumpstart")(), 0);
    void* p = zmalloc(default_zone(), 8);
    const std::string out = capture_stderr([&] {
        fn<void (*)(const char*, int)>("_probe_printf")("hello", 42);
        fn<void (*)(void*)>("_probe_print_ptr_info")(p);
    });
    zfree(default_zone(), p);
    EXPECT_NE(out.find("malloc_probe(" + std::to_string(getpid()) + ") malloc: hello 42\n"), std::string::npos) << out;
    EXPECT_NE(out.find("DefaultMallocZone"), std::string::npos) << out;
}

TEST_F(DarwinMalloc, ConcurrentRegistrationAndLookup) {
    constexpr int kThreads = 4;
    constexpr int kRounds = 300;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([] {
            attach_thread();
            for (int i = 0; i < kRounds; ++i) {
                Zone* made = zone("_probe_create_zone");
                void* p = zmalloc(made, 32);
                EXPECT_NE(from_ptr(p), nullptr);
                zfree(made, p);
                fn<void (*)(Zone*)>("_probe_destroy_zone")(made);
            }
        });
    }
    for (std::thread& t : threads) t.join();
    for (Zone* z : all_zones()) {
        EXPECT_NE(fn<const char* (*)(Zone*)>("_probe_get_name")(z), nullptr) << "only named zones are left";
    }
}

// A block from the client's own heap, as Studio's mimalloc gives out, goes back to that heap.
TEST(DarwinDataFree, NoCopyDataFreesThroughTheClientsHeap) {
    attach_thread();
    auto* linker = new loader::Linker({});
    linker->add_host_library(make_libsystem());
    linker->add_host_library(make_libobjc());
    linker->add_host_library(make_foundation());
    attach_objc(*linker);
    const Result<void> loaded =
        linker->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "malloc_probe");
    ASSERT_TRUE(loaded) << loaded.error().message;
    set_loaded_images(linker->images());
    set_linker(linker);
    char* argv[] = {const_cast<char*>("malloc_probe"), nullptr};
    char* envp[] = {nullptr};
    ASSERT_TRUE(linker->run_initializers(1, argv, envp));

    Zone* custom = probe<Zone* (*)()>(linker, "_probe_custom_zone")();
    probe<void (*)(Zone*)>(linker, "_probe_register")(custom);
    probe<void (*)()>(linker, "_probe_reset_counts")();
    void* block = probe<void* (*)(Zone*, std::size_t)>(linker, "_probe_zone_malloc")(custom, 24);
    ASSERT_NE(block, nullptr);
    std::memcpy(block, "studio", 7);

    fnd::Id data = fnd::msg(fnd::cmsg(objc::class_named("NSData"), "alloc"),
                            "initWithBytesNoCopy:length:freeWhenDone:", block, std::uint64_t{7}, true);
    ASSERT_NE(data, nullptr);
    EXPECT_STREQ(static_cast<const char*>(fnd::msg<const void*>(data, "bytes")), "studio");
    EXPECT_EQ(probe<int (*)(int)>(linker, "_probe_count")(kFree), 1);
    objc::release(data);

    block = probe<void* (*)(Zone*, std::size_t)>(linker, "_probe_zone_malloc")(custom, 24);
    ASSERT_NE(block, nullptr);
    std::memcpy(block, "studio", 7);
    fnd::Id text =
        fnd::msg(fnd::cmsg(objc::class_named("NSString"), "alloc"),
                 "initWithBytesNoCopy:length:encoding:freeWhenDone:", block, std::uint64_t{6}, std::uint64_t{4}, true);
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(fnd::utf8_of(text), "studio");
    EXPECT_EQ(probe<int (*)(int)>(linker, "_probe_count")(kFree), 2);
    objc::release(text);
    probe<void (*)(Zone*)>(linker, "_probe_unregister")(custom);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
