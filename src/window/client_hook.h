// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace nightcap::window {

template <typename R, typename... Args>
class ClientHook final {
public:
    using Fn = R (*)(void* context, Args... args);
    using CallResult = std::conditional_t<std::is_void_v<R>, bool, std::optional<R>>;

    explicit ClientHook(bool enabled = true) : enabled_(enabled) {}
    ClientHook(const ClientHook&) = delete;
    ClientHook& operator=(const ClientHook&) = delete;

    bool Enable() {
        const std::lock_guard guard(lock_);
        return !std::exchange(enabled_, true);
    }

    void Disable() {
        {
            const std::lock_guard guard(lock_);
            enabled_ = false;
        }
        Detach();
    }

    bool Attach(Fn fn, void* context) {
        if (fn == nullptr || context == nullptr) return false;
        const std::lock_guard guard(lock_);
        if (!enabled_ || detaching_ || target_.fn != nullptr) return false;
        target_ = Target{fn, context};
        return true;
    }

    void Detach() {
        std::unique_lock guard(lock_);
        const std::size_t nested = NestedOnThisThread();
        if (detaching_ && nested > 0) {
            target_ = Target{};
            return;
        }
        settled_.wait(guard, [this] { return !detaching_; });
        detaching_ = true;
        target_ = Target{};
        settled_.wait(guard, [this, nested] { return running_ == nested; });
        detaching_ = false;
        settled_.notify_all();
    }

    bool attached() const {
        const std::lock_guard guard(lock_);
        return target_.fn != nullptr;
    }

    CallResult Call(Args... args) {
        std::unique_lock guard(lock_);
        const Target target = target_;
        if (target.fn == nullptr) return CallResult{};
        ++running_;
        guard.unlock();
        ThreadCalls().push_back(this);
        const auto finish = [this] {
            auto& calls = ThreadCalls();
            calls.erase(std::find(calls.rbegin(), calls.rend(), this).base() - 1);
            const std::lock_guard relock(lock_);
            --running_;
            settled_.notify_all();
        };
        if constexpr (std::is_void_v<R>) {
            target.fn(target.context, args...);
            finish();
            return true;
        } else {
            R result = target.fn(target.context, args...);
            finish();
            return CallResult{std::move(result)};
        }
    }

private:
    struct Target {
        Fn fn = nullptr;
        void* context = nullptr;
    };

    static std::vector<const void*>& ThreadCalls() {
        thread_local std::vector<const void*> calls;
        return calls;
    }

    std::size_t NestedOnThisThread() const {
        const auto& calls = ThreadCalls();
        return static_cast<std::size_t>(std::count(calls.begin(), calls.end(), static_cast<const void*>(this)));
    }

    mutable std::mutex lock_;
    std::condition_variable settled_;
    Target target_;
    std::size_t running_ = 0;
    bool enabled_ = true;
    bool detaching_ = false;
};

}
