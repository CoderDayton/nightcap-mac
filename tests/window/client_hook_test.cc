// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/client_hook.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

namespace nightcap::window {
namespace {

using Hook = ClientHook<int, int>;

int Twice(void*, int value) { return value * 2; }

TEST(ClientHookTest, HoldsOneCallbackAtATime) {
    Hook hook;
    int context = 0;
    EXPECT_FALSE(hook.Call(1).has_value());
    EXPECT_FALSE(hook.Attach(nullptr, &context));
    EXPECT_FALSE(hook.Attach(&Twice, nullptr));
    EXPECT_TRUE(hook.Attach(&Twice, &context));
    EXPECT_FALSE(hook.Attach(&Twice, &context));
    EXPECT_EQ(hook.Call(4), 8);
    hook.Detach();
    EXPECT_FALSE(hook.attached());
    EXPECT_TRUE(hook.Attach(&Twice, &context));
}

TEST(ClientHookTest, ADisabledHookRefusesCallbacksUntilEnabled) {
    ClientHook<void> hook(false);
    int context = 0;
    EXPECT_FALSE(hook.Attach([](void*) {}, &context));
    EXPECT_TRUE(hook.Enable());
    EXPECT_FALSE(hook.Enable());
    EXPECT_TRUE(hook.Attach([](void*) {}, &context));
    EXPECT_TRUE(hook.Call());
    hook.Disable();
    EXPECT_FALSE(hook.Call());
    EXPECT_FALSE(hook.Attach([](void*) {}, &context));
}

struct SelfDetaching {
    Hook* hook = nullptr;
    int detaches = 0;
};

TEST(ClientHookTest, ACallbackCanDetachItselfAndTwice) {
    Hook hook;
    SelfDetaching state{&hook};
    ASSERT_TRUE(hook.Attach(
        [](void* context, int value) {
            auto* self = static_cast<SelfDetaching*>(context);
            self->hook->Detach();
            self->hook->Detach();
            ++self->detaches;
            return value;
        },
        &state));
    EXPECT_EQ(hook.Call(5), 5);
    EXPECT_EQ(state.detaches, 1);
    EXPECT_FALSE(hook.attached());
}

struct Blocking {
    Hook* hook = nullptr;
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
    std::atomic<bool> returned{false};
};

TEST(ClientHookTest, AnExternalDetachWaitsForTheRunningCallback) {
    Hook hook;
    Blocking state{&hook};
    ASSERT_TRUE(hook.Attach(
        [](void* context, int value) {
            auto* self = static_cast<Blocking*>(context);
            self->entered = true;
            while (!self->release) std::this_thread::yield();
            self->hook->Detach();
            self->returned = true;
            return value;
        },
        &state));
    std::thread caller([&hook] { hook.Call(1); });
    while (!state.entered) std::this_thread::yield();
    std::atomic<bool> detached{false};
    std::thread detacher([&] {
        hook.Detach();
        detached = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(detached.load());
    int other = 0;
    EXPECT_FALSE(hook.Attach(&Twice, &other)) << "no attach while a detach waits";
    state.release = true;
    detacher.join();
    caller.join();
    EXPECT_TRUE(state.returned.load());
    EXPECT_TRUE(detached.load());
    EXPECT_TRUE(hook.Attach(&Twice, &other));
}

TEST(ClientHookTest, ConcurrentDetachesAllReturnAfterTheCallback) {
    Hook hook;
    Blocking state{&hook};
    ASSERT_TRUE(hook.Attach(
        [](void* context, int value) {
            auto* self = static_cast<Blocking*>(context);
            self->entered = true;
            while (!self->release) std::this_thread::yield();
            self->returned = true;
            return value;
        },
        &state));
    std::thread caller([&hook] { hook.Call(1); });
    while (!state.entered) std::this_thread::yield();
    std::atomic<int> done{0};
    std::thread a([&] { hook.Detach(), ++done; });
    std::thread b([&] { hook.Detach(), ++done; });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(done.load(), 0);
    state.release = true;
    a.join();
    b.join();
    caller.join();
    EXPECT_EQ(done.load(), 2);
    EXPECT_TRUE(state.returned.load());
}

}
}
