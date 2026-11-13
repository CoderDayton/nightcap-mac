// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "window/present_observer.h"

#include <gtest/gtest.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace nightcap::window {
namespace {

TEST(PresentLifecycleGateTest, DeactivateWaitsForPresentWork) {
  PresentLifecycleGate gate;
  ASSERT_TRUE(gate.Activate());

  std::mutex mutex;
  std::condition_variable condition;
  bool present_work_entered = false;
  bool operation_started = false;
  bool finish_present_work = false;
  std::atomic<int> sequence{0};
  int present_work_finished = 0;
  int operation_finished = 0;

  std::thread presenter([&] {
    auto present_scope = gate.EnterPresent();
    if (!present_scope) {
      return;
    }
    {
      std::unique_lock<std::mutex> lock(mutex);
      present_work_entered = true;
      condition.notify_all();
      condition.wait(lock, [&] { return finish_present_work; });
    }
    present_work_finished = sequence.fetch_add(1, std::memory_order_acq_rel) + 1;
  });

  {
    std::unique_lock<std::mutex> lock(mutex);
    condition.wait(lock, [&] { return present_work_entered; });
  }
  std::thread deactivator([&] {
    {
      std::lock_guard<std::mutex> lock(mutex);
      operation_started = true;
      condition.notify_all();
    }
    gate.Deactivate();
    operation_finished = sequence.fetch_add(1, std::memory_order_acq_rel) + 1;
  });
  {
    std::unique_lock<std::mutex> lock(mutex);
    condition.wait(lock, [&] { return operation_started; });
    finish_present_work = true;
    condition.notify_all();
  }

  presenter.join();
  deactivator.join();

  EXPECT_GT(present_work_finished, 0);
  EXPECT_GT(operation_finished, present_work_finished);
  EXPECT_FALSE(gate.EnterPresent());
}

TEST(PresentLifecycleGateTest, PresentsOnlyWhileActive) {
  PresentLifecycleGate gate;
  EXPECT_FALSE(gate.EnterPresent());

  ASSERT_TRUE(gate.Activate());
  EXPECT_FALSE(gate.Activate());
  EXPECT_TRUE(gate.EnterPresent());
  gate.Deactivate();
  EXPECT_FALSE(gate.EnterPresent());

  ASSERT_TRUE(gate.Activate());
  EXPECT_TRUE(gate.EnterPresent());
}

}  // namespace
}  // namespace nightcap::window
