// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#if defined(NIGHTCAP_DARWIN_FIXTURE_DIR) && defined(NIGHTCAP_DARWIN_ROOT)

#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;

class DarwinObjcExceptions : public ::testing::Test {
protected:
    void SetUp() override {
        loader::LoadOptions options;
        options.system_root = NIGHTCAP_DARWIN_ROOT;
        linker_ = load_probe("objc_exception_probe", options, true);
    }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinObjcExceptions, CppExceptionsPassObjcCatchClauses) {
    // 42 thrown, one destructor ran on the way; @catch(id) must not take an int.
    EXPECT_EQ(call("_probe_cpp_through_objc_frame"), 1042);
}

TEST_F(DarwinObjcExceptions, ObjcTryInsideCppTryStillReachesTheCppCatch) {
    EXPECT_EQ(call("_probe_cpp_caught_around_objc_try"), 7);
}

TEST_F(DarwinObjcExceptions, ThrownObjectsAreCaughtByTheirClass) {
    EXPECT_EQ(call("_probe_throw_objc_object"), 2);
    EXPECT_EQ(call("_probe_throw_objc_object_caught_as_id"), 3);
}

TEST_F(DarwinObjcExceptions, ThrownObjectsPassCppClassHandlers) {
    EXPECT_EQ(call("_probe_objc_object_passes_cpp_class_catch"), 4);
}

TEST_F(DarwinObjcExceptions, FinallyBlocksRunWhileUnwinding) {
    EXPECT_EQ(call("_probe_finally_runs_during_unwind"), 10);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
