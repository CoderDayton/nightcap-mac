// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/present_gate.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

namespace nightcap::window {
namespace {

TEST(PresentGateTest, EnterFailsWhileInactive) {
    PresentGate gate;
    EXPECT_FALSE(gate.Enter());
    ASSERT_TRUE(gate.Activate());
    EXPECT_TRUE(gate.Enter());
    gate.Deactivate();
    EXPECT_FALSE(gate.Enter());
}

TEST(PresentGateTest, ActivateTwiceFails) {
    PresentGate gate;
    EXPECT_TRUE(gate.Activate());
    EXPECT_FALSE(gate.Activate());
}

TEST(PresentGateTest, ReactivatesAfterDeactivate) {
    PresentGate gate;
    ASSERT_TRUE(gate.Activate());
    gate.Deactivate();
    EXPECT_TRUE(gate.Activate());
    EXPECT_TRUE(gate.Enter());
}

TEST(PresentGateTest, DeactivateWaitsForAnOpenScope) {
    PresentGate gate;
    ASSERT_TRUE(gate.Activate());
    std::atomic<bool> deactivated{false};
    std::thread deactivator;
    {
        PresentGate::Scope scope = gate.Enter();
        ASSERT_TRUE(scope);
        deactivator = std::thread([&] {
            gate.Deactivate();
            deactivated.store(true);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        EXPECT_FALSE(deactivated.load());
    }
    deactivator.join();
    EXPECT_TRUE(deactivated.load());
    EXPECT_FALSE(gate.Enter());
}

TEST(PresentGateTest, MovedScopeKeepsTheGateOpen) {
    PresentGate gate;
    ASSERT_TRUE(gate.Activate());
    PresentGate::Scope first = gate.Enter();
    PresentGate::Scope second = std::move(first);
    EXPECT_FALSE(first);
    EXPECT_TRUE(second);
}

}
}
