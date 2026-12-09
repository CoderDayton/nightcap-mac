// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "freer.h"

#include <pthread.h>

#include <utility>

namespace nightcap::metal {

Freer::Freer() : thread_([this] { Run(); }) {}

Freer::~Freer() { Stop(); }

void Freer::Push(std::function<void()> job) {
    {
        const std::lock_guard guard(lock_);
        if (!stopping_) {
            queue_.push_back(std::move(job));
            wake_.notify_one();
            return;
        }
    }
    job();
}

void Freer::Stop() {
    {
        const std::lock_guard guard(lock_);
        stopping_ = true;
    }
    wake_.notify_one();
    if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) thread_.join();
}

void Freer::Run() {
    pthread_setname_np(pthread_self(), "nightcap-free");
    std::unique_lock guard(lock_);
    for (;;) {
        wake_.wait(guard, [&] { return stopping_ || !queue_.empty(); });
        if (queue_.empty()) return;
        std::function<void()> job = std::move(queue_.front());
        queue_.pop_front();
        guard.unlock();
        job();
        guard.lock();
    }
}

}
