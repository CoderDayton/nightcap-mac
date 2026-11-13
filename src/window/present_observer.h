// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_WINDOW_PRESENT_OBSERVER_H_
#define NIGHTCAP_WINDOW_PRESENT_OBSERVER_H_

#include <mutex>
#include <utility>

namespace nightcap::window {

class PresentLifecycleGate final {
 public:
  class PresentScope final {
   public:
    PresentScope(PresentScope&&) noexcept = default;
    PresentScope& operator=(PresentScope&&) noexcept = delete;

    PresentScope(const PresentScope&) = delete;
    PresentScope& operator=(const PresentScope&) = delete;

    explicit operator bool() const { return lifecycle_lock_.owns_lock(); }

   private:
    friend class PresentLifecycleGate;

    PresentScope() = default;
    explicit PresentScope(std::unique_lock<std::mutex> lifecycle_lock)
        : lifecycle_lock_(std::move(lifecycle_lock)) {}

    std::unique_lock<std::mutex> lifecycle_lock_;
  };

  PresentLifecycleGate() = default;
  PresentLifecycleGate(const PresentLifecycleGate&) = delete;
  PresentLifecycleGate& operator=(const PresentLifecycleGate&) = delete;

  bool Activate() {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (active_) {
      return false;
    }
    active_ = true;
    return true;
  }

  void Deactivate() {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    active_ = false;
  }

  PresentScope EnterPresent() {
    std::unique_lock<std::mutex> lock(lifecycle_mutex_);
    if (!active_) {
      lock.unlock();
      return PresentScope();
    }
    return PresentScope(std::move(lock));
  }

 private:
  std::mutex lifecycle_mutex_;
  bool active_ = false;
};

}  // namespace nightcap::window

#endif  // NIGHTCAP_WINDOW_PRESENT_OBSERVER_H_
