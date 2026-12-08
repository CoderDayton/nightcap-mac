// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "darwin/objc/objc_runtime.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;

class DarwinObjc : public ::testing::Test {
protected:
    void SetUp() override { linker_ = load_probe("objc_probe", {}, true); }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinObjc, LoadRunsOncePerClassBeforeMain) { EXPECT_EQ(call("_probe_load_count"), 1); }

TEST_F(DarwinObjc, MessagesReachMethods) { EXPECT_EQ(call("_probe_counter"), 2); }

TEST_F(DarwinObjc, InitializeRunsLazilyAndSuperclassFirst) {
    EXPECT_EQ(call("_probe_initialize_count"), 0);
    EXPECT_EQ(call("_probe_counter"), 2);
    EXPECT_EQ(call("_probe_initialize_count"), 1);
    EXPECT_EQ(call("_probe_counter"), 2);
    EXPECT_EQ(call("_probe_initialize_count"), 1);
    // Step inherits +initialize, so it runs for Step too.
    EXPECT_EQ(call("_probe_subclass"), 102);
    EXPECT_EQ(call("_probe_initialize_count"), 2);
}

TEST_F(DarwinObjc, SuperSendsGoToTheSuperclass) { EXPECT_EQ(call("_probe_subclass"), 102); }

TEST_F(DarwinObjc, CategoriesAddMethods) { EXPECT_EQ(call("_probe_category"), 6); }

TEST_F(DarwinObjc, LargeStructsReturnThroughMsgSendStret) { EXPECT_EQ(call("_probe_struct_return"), 246); }

TEST_F(DarwinObjc, VariadicMethodsKeepTheirArguments) { EXPECT_EQ(call("_probe_variadic"), 10); }

TEST_F(DarwinObjc, FloatingPointArgumentsAndReturnsSurviveTheStub) { EXPECT_EQ(call("_probe_double_return"), 25); }

TEST_F(DarwinObjc, MessagesToNilReturnZero) { EXPECT_EQ(call("_probe_nil_message"), 0); }

TEST_F(DarwinObjc, ProtocolConformanceIsReported) { EXPECT_EQ(call("_probe_protocol"), 107); }

TEST_F(DarwinObjc, ANilClassOrIvarIsRefused) { EXPECT_EQ(call("_probe_nil_class"), 0); }

TEST_F(DarwinObjc, ReflectionAnswersFromTheClassTable) { EXPECT_EQ(call("_probe_reflection"), 1010); }

TEST_F(DarwinObjc, RetainCountsFollowRetainAndRelease) { EXPECT_EQ(call("_probe_retain_counts"), 3); }

TEST_F(DarwinObjc, ReleasingTheLastReferenceRunsDealloc) {
    EXPECT_EQ(call("_probe_dealloc_count"), 0);
    EXPECT_EQ(call("_probe_counter"), 2);
    EXPECT_EQ(call("_probe_dealloc_count"), 1);
}

TEST_F(DarwinObjc, AutoreleasePoolsReleaseOnPop) { EXPECT_EQ(call("_probe_autorelease_pool"), 2); }

TEST(DarwinObjcLayout, SubclassesSlideOverALargerHostSuperclass) {
    attach_thread();
    auto* linker = new loader::Linker;
    linker->add_host_library(make_libsystem());
    loader::HostLibrary objc = make_libobjc();
    // HostBase is a word wider than the one the fixture was compiled against.
    objc::Class base = objc::class_named("HostBase");
    if (base == nullptr) {
        base = objc::class_allocate_pair(&objc::g_nsobject_class, "HostBase", 0);
        ASSERT_NE(base, nullptr);
        objc::class_add_ivar(base, "wide", 24, 3, "[24c]");
        objc::class_register_pair(base);
    }
    linker->add_host_library(std::move(objc));
    loader::HostLibrary host("/usr/lib/libhostbase.dylib");
    host.define("_OBJC_CLASS_$_HostBase", base).define("_OBJC_METACLASS_$_HostBase", base->isa);
    linker->add_host_library(std::move(host));
    attach_objc(*linker);
    ASSERT_TRUE(linker->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "objc_slide_probe"));
    set_loaded_images(linker->images());
    set_linker(linker);
    char* argv[] = {const_cast<char*>("objc_slide_probe"), nullptr};
    char* envp[] = {nullptr};
    ASSERT_TRUE(linker->run_initializers(1, argv, envp));

    const objc::Class derived = objc::class_named("Derived");
    ASSERT_NE(derived, nullptr);
    const objc::Ivar* tag = objc::class_find_ivar(derived, "tag");
    ASSERT_NE(tag, nullptr);
    EXPECT_EQ(*tag->offset, 8 + 24) << "after the host's 24-byte ivar, not the compiled 8";
    EXPECT_EQ(objc::class_instance_size(derived), 8 + 24 + 8 + 8);
    EXPECT_EQ(testing::probe<int (*)()>(linker, "_probe_slide")(), 1);
}

std::atomic<bool> g_slow_initialized{false};
objc::Class g_slow_class = nullptr;

int slow_ping(objc::Class, objc::Sel) { return g_slow_initialized.load() ? 1 : 0; }
void slow_initialize(objc::Class self, objc::Sel) {
    if (self != g_slow_class) return;
    (void)objc::send<int>(reinterpret_cast<objc::Id>(self), objc::sel_register("ping"));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    g_slow_initialized.store(true);
}

TEST_F(DarwinObjc, AClassMethodOnAnotherThreadWaitsForInitialize) {
    g_slow_class = objc::class_allocate_pair(&objc::g_nsobject_class, "NcSlowInitialize", 0);
    ASSERT_NE(g_slow_class, nullptr);
    objc::class_add_method(g_slow_class->isa, objc::sel_register("initialize"),
                           reinterpret_cast<objc::Imp>(&slow_initialize), "v16@0:8");
    objc::class_add_method(g_slow_class->isa, objc::sel_register("ping"), reinterpret_cast<objc::Imp>(&slow_ping),
                           "i16@0:8");
    objc::class_register_pair(g_slow_class);
    const auto receiver = reinterpret_cast<objc::Id>(g_slow_class);
    std::thread first([&] { (void)objc::send<int>(receiver, objc::sel_register("ping")); });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(objc::send<int>(receiver, objc::sel_register("ping")), 1) << "answered before +initialize finished";
    first.join();
}

}  // namespace
}  // namespace nightcap::darwin
