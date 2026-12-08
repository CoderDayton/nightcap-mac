// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;

class DarwinObjcArc : public ::testing::Test {
protected:
    void SetUp() override { linker_ = load_probe("objc_arc_probe", {}, true); }

    int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }

    loader::Linker* linker_ = nullptr;
};

TEST_F(DarwinObjcArc, WeakReferencesZeroWhenTheObjectDies) { EXPECT_EQ(call("_probe_weak_zeroing"), 10); }

TEST_F(DarwinObjcArc, AtomicStrongPropertiesRetainAndRelease) { EXPECT_EQ(call("_probe_atomic_property"), 10); }

TEST_F(DarwinObjcArc, NonatomicStrongPropertiesRetainAndRelease) { EXPECT_EQ(call("_probe_nonatomic_property"), 10); }

TEST_F(DarwinObjcArc, CopyPropertiesStoreACopy) { EXPECT_EQ(call("_probe_copy_property"), 109); }

TEST_F(DarwinObjcArc, AssociatedObjectsDieWithTheirOwner) { EXPECT_EQ(call("_probe_associated_object"), 10); }

TEST_F(DarwinObjcArc, SyncLocksAreRecursiveAndReportUnbalancedExits) { EXPECT_EQ(call("_probe_sync_nested"), 1 - 10); }

TEST_F(DarwinObjcArc, ReturnValuesSurviveUntilThePoolDrains) { EXPECT_EQ(call("_probe_return_values"), 10); }

TEST_F(DarwinObjcArc, ThreadExitReleasesWhatItAutoreleased) {
    EXPECT_EQ(call("_probe_thread_exit_drains_its_pool"), 0);
}

TEST_F(DarwinObjcArc, BlocksRetainWhatTheyCapture) { EXPECT_EQ(call("_probe_block_capture"), 11); }

TEST_F(DarwinObjcArc, ScopeEndReleasesLocals) {
    EXPECT_EQ(call("_probe_scope_releases"), 0);
    EXPECT_EQ(call("_probe_alive"), 0);
}

TEST_F(DarwinObjcArc, ReturnedValuesHandedToArcCallersSkipThePool) {
    EXPECT_EQ(call("_probe_returned_values_skip_the_pool"), 0);
}

}  // namespace
}  // namespace nightcap::darwin
