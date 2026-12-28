// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_SURFACE_COMMITS_H_
#define NIGHTCAP_GRAPHICS_SURFACE_COMMITS_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>
#include <utility>

namespace nightcap::graphics {

// Busy: a present held the window's surface for longer than a commit waits, so trying again can work.
enum class PaintResult : std::uint8_t { kShown, kBusy, kFailed };

// The size of the picture a surface shows. Read and written only with its commits held.
struct SurfacePixels {
    int width = 0, height = 0;
};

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

    // Waits, up to the timeout, until the GPU has finished the frames already presented. Until then the compositor
    // holds back any change to the surface, a pointer lock included. The window's swapchain sets it.
    using Settler = bool (*)(void* context, std::uint64_t timeout_ns);
    void SetSettler(Settler settler, void* context) {
        const std::lock_guard guard(settler_lock_);
        settler_ = settler;
        settler_context_ = context;
    }
    void ClearSettler(void* context) {
        const std::lock_guard guard(settler_lock_);
        if (settler_context_ != context) return;
        settler_ = nullptr;
        settler_context_ = nullptr;
    }
    // True when nothing is left in flight, or nothing can wait.
    bool Settle(std::uint64_t timeout_ns) {
        const std::lock_guard guard(settler_lock_);
        return settler_ == nullptr || settler_(settler_context_, timeout_ns);
    }

private:
    static bool& Holding() {
        thread_local bool holding = false;
        return holding;
    }

    std::timed_mutex mutex_;
    std::atomic<int> commits_waiting_{0};
    std::mutex settler_lock_;
    Settler settler_ = nullptr;
    void* settler_context_ = nullptr;
};

inline SurfaceCommits& WindowSurfaceCommits() {
    static SurfaceCommits commits;
    return commits;
}

}

#endif
