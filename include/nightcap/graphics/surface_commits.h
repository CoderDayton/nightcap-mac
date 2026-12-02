// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_SURFACE_COMMITS_H_
#define NIGHTCAP_GRAPHICS_SURFACE_COMMITS_H_

#include <chrono>
#include <mutex>
#include <utility>

namespace nightcap::graphics {

// With Wayland explicit sync, one present sends the window surface's acquire point, buffer and commit as separate
// requests. A commit from another thread between them carries an acquire point without a buffer, a protocol error
// that ends the connection. Presents hold this lock, and SDL calls that commit the window surface take it too.
class SurfaceCommits {
 public:
  // A present can block while the compositor holds frames back, so a commit goes ahead after this long.
  static constexpr std::chrono::milliseconds kCommitWait{50};

  class [[nodiscard]] Hold {
   public:
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;
    ~Hold() {
      if (lock_.owns_lock()) Holding() = false;
    }

    bool held() const { return lock_.owns_lock(); }

   private:
    friend class SurfaceCommits;
    explicit Hold(std::unique_lock<std::timed_mutex> lock) : lock_(std::move(lock)) {
      if (lock_.owns_lock()) Holding() = true;
    }

    std::unique_lock<std::timed_mutex> lock_;
  };

  Hold ForPresent() { return Holding() ? Hold({}) : Hold(std::unique_lock(mutex_)); }

  Hold ForCommit(std::chrono::milliseconds wait = kCommitWait) {
    return Holding() ? Hold({}) : Hold(std::unique_lock(mutex_, wait));
  }

 private:
  static bool& Holding() {
    thread_local bool holding = false;
    return holding;
  }

  std::timed_mutex mutex_;
};

inline SurfaceCommits& WindowSurfaceCommits() {
  static SurfaceCommits commits;
  return commits;
}

}

#endif
