// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <pthread.h>

#include <cstring>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR
#include "probe_image.h"
#endif

namespace nightcap::darwin {
namespace {

// sync.cc relies on this: Darwin's static rwlock initializer zeroes the
// bytes where the host rwlock lives.
TEST(DarwinRwlock, ZeroIsTheHostInitializer) {
    const pthread_rwlock_t initializer = PTHREAD_RWLOCK_INITIALIZER;
    const pthread_rwlock_t zero{};
    EXPECT_EQ(std::memcmp(&initializer, &zero, sizeof zero), 0);
}

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

class DarwinPthread : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = testing::load_probe("pthread_probe"); }

    template <typename F>
    static F probe(const char* name) {
        return testing::probe<F>(linker_, name);
    }

    static loader::Linker* linker_;
};

loader::Linker* DarwinPthread::linker_ = nullptr;

TEST_F(DarwinPthread, StaticMutexUnderContention) {
    EXPECT_EQ(probe<long (*)(long)>("_probe_contended_mutex")(50'000), 200'000);
}

TEST_F(DarwinPthread, MutexKinds) { EXPECT_EQ(probe<int (*)()>("_probe_mutex_kinds")(), 0); }
TEST_F(DarwinPthread, ConditionVariable) { EXPECT_EQ(probe<int (*)()>("_probe_cond")(), 0); }
TEST_F(DarwinPthread, OnceRunsOnce) { EXPECT_EQ(probe<int (*)()>("_probe_once")(), 1); }
TEST_F(DarwinPthread, StaticRwlock) { EXPECT_EQ(probe<int (*)()>("_probe_rwlock")(), 0); }
TEST_F(DarwinPthread, KeysAreEightBytesAndRunDestructors) { EXPECT_EQ(probe<int (*)()>("_probe_keys")(), 1); }
TEST_F(DarwinPthread, DetachStateUsesDarwinValues) { EXPECT_EQ(probe<int (*)()>("_probe_detach_state")(), 2); }
TEST_F(DarwinPthread, InheritSchedUsesDarwinValues) { EXPECT_EQ(probe<int (*)()>("_probe_inherit_sched")(), 112); }
TEST_F(DarwinPthread, CancelStateUsesDarwinValues) { EXPECT_EQ(probe<int (*)()>("_probe_cancel_state")(), 11); }
TEST_F(DarwinPthread, CanceledThreadsJoinWithDarwinsMarker) { EXPECT_EQ(probe<long (*)()>("_probe_cancel_join")(), 1); }
TEST_F(DarwinPthread, KillTranslatesSignals) { EXPECT_EQ(probe<int (*)()>("_probe_thread_kill")(), 11); }
TEST_F(DarwinPthread, ScopePolicyAndProtocolAnswerLikeAMac) {
    EXPECT_EQ(probe<int (*)()>("_probe_scope_policy_protocol")(), 0x1f);
}
TEST_F(DarwinPthread, GsSlotZeroIsSelf) { EXPECT_EQ(probe<int (*)()>("_probe_gs_self")(), 1); }
TEST_F(DarwinPthread, ThreadInfo) { EXPECT_EQ(probe<int (*)()>("_probe_thread_info")(), 0); }
TEST_F(DarwinPthread, ANullThreadIsNoSuchThread) { EXPECT_EQ(probe<int (*)()>("_probe_null_thread")(), 0); }
TEST_F(DarwinPthread, Ulock64) { EXPECT_EQ(probe<int (*)()>("_probe_ulock")(), 0); }

#endif

}  // namespace
}  // namespace nightcap::darwin
