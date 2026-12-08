// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_WINDOW_PRESENT_GATE_H_
#define NIGHTCAP_WINDOW_PRESENT_GATE_H_

#include <mutex>
#include <utility>

namespace nightcap::window {

class PresentGate {
public:
    class Scope {
    public:
        Scope() = default;
        Scope(Scope&&) noexcept = default;
        Scope& operator=(Scope&&) noexcept = default;
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

        explicit operator bool() const { return lock_.owns_lock(); }

    private:
        friend class PresentGate;
        explicit Scope(std::unique_lock<std::mutex> lock) : lock_(std::move(lock)) {}

        std::unique_lock<std::mutex> lock_;
    };

    bool Activate() {
        const std::lock_guard lock(mutex_);
        if (active_) return false;
        active_ = true;
        return true;
    }

    void Deactivate() {
        const std::lock_guard lock(mutex_);
        active_ = false;
    }

    Scope Enter() {
        std::unique_lock lock(mutex_);
        if (!active_) return Scope();
        return Scope(std::move(lock));
    }

private:
    std::mutex mutex_;
    bool active_ = false;
};

}

#endif
