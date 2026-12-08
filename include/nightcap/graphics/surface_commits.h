// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_SURFACE_COMMITS_H_
#define NIGHTCAP_GRAPHICS_SURFACE_COMMITS_H_

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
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

    // A waiting commit goes first: a presenter swapping back to back would otherwise take the lock straight back and
    // run the commit out of time. Uncontended, this costs one relaxed load.
    Hold ForPresent() {
        if (Holding()) return Hold({});
        while (commits_waiting_.load(std::memory_order_relaxed) != 0) std::this_thread::yield();
        return Hold(std::unique_lock(mutex_));
    }

    Hold ForCommit(std::chrono::milliseconds wait = kCommitWait) {
        if (Holding()) return Hold({});
        commits_waiting_.fetch_add(1, std::memory_order_relaxed);
        std::unique_lock lock(mutex_, wait);
        commits_waiting_.fetch_sub(1, std::memory_order_relaxed);
        return Hold(std::move(lock));
    }

private:
    static bool& Holding() {
        thread_local bool holding = false;
        return holding;
    }

    std::timed_mutex mutex_;
    std::atomic<int> commits_waiting_{0};
};

inline SurfaceCommits& WindowSurfaceCommits() {
    static SurfaceCommits commits;
    return commits;
}

}

#endif
