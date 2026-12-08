// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "buffer_recycler.h"

#include <pthread.h>

#include <algorithm>
#include <cstddef>

#include "nightcap/perf/trace.h"

namespace nightcap::metal {

BufferRecycler::BufferRecycler(VmaAllocator allocator) : allocator_(allocator) {
    worker_ = std::thread([this] {
        pthread_setname_np(pthread_self(), "nc-buffer-zero");
        Zero();
    });
}

BufferRecycler::~BufferRecycler() {
    Stop();
    std::vector<Held> doomed;
    {
        const std::lock_guard guard(lock_);
        doomed.assign(clean_.begin(), clean_.end());
        doomed.insert(doomed.end(), dirty_.begin(), dirty_.end());
        clean_.clear();
        dirty_.clear();
        bytes_ = 0;
    }
    Destroy(doomed);
}

void BufferRecycler::Stop() {
    {
        const std::lock_guard guard(lock_);
        if (stopping_) return;
        stopping_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}

bool BufferRecycler::Give(const Held& held) {
    if (held.contents == nullptr || held.length < kSmallest) return false;
    std::vector<Held> doomed;
    bool taken = false;
    {
        const std::lock_guard guard(lock_);
        DropIdle(doomed);
        if (!stopping_ && MakeRoom(held.allocated, doomed)) {
            dirty_.push_back(held);
            bytes_ += held.allocated;
            taken = true;
        }
    }
    Destroy(doomed);
    if (taken) wake_.notify_one();
    return taken;
}

std::optional<BufferRecycler::Held> BufferRecycler::Take(std::uint64_t length, StorageMode storage) {
    if (length < kSmallest) return std::nullopt;
    const std::lock_guard guard(lock_);
    const auto it = std::find_if(clean_.begin(), clean_.end(),
                                 [&](const Held& h) { return h.length == length && h.storage == storage; });
    if (it == clean_.end()) return std::nullopt;
    Held out = *it;
    clean_.erase(it);
    bytes_ -= out.allocated;
    return out;
}

std::uint64_t BufferRecycler::held_bytes() const {
    const std::lock_guard guard(lock_);
    return bytes_;
}

void BufferRecycler::Zero() {
    std::unique_lock guard(lock_);
    for (;;) {
        wake_.wait_for(guard, kIdle, [this] { return stopping_ || !dirty_.empty(); });
        if (stopping_) return;
        if (dirty_.empty()) {
            std::vector<Held> doomed;
            DropIdle(doomed);
            guard.unlock();
            Destroy(doomed);
            guard.lock();
            continue;
        }
        Held held = dirty_.front();
        dirty_.pop_front();
        guard.unlock();
        {
            perf::TraceScope zone(perf::ActiveProfileTrace(), "zero recycled buffer", "memory");
            zone.Arg("kib", static_cast<std::int64_t>(held.length >> 10));
            std::fill_n(static_cast<std::byte*>(held.contents), held.length, std::byte{0});
        }
        held.ready = std::chrono::steady_clock::now();
        guard.lock();
        clean_.push_back(held);
    }
}

void BufferRecycler::DropIdle(std::vector<Held>& doomed) {
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(clean_, [&](const Held& h) {
        if (now - h.ready < kIdle) return false;
        doomed.push_back(h);
        bytes_ -= h.allocated;
        return true;
    });
}

bool BufferRecycler::MakeRoom(std::uint64_t bytes, std::vector<Held>& doomed) {
    if (bytes > kBudget) return false;
    std::sort(clean_.begin(), clean_.end(), [](const Held& a, const Held& b) { return a.ready < b.ready; });
    std::size_t evicted = 0;
    while (bytes_ + bytes > kBudget && evicted < clean_.size()) {
        doomed.push_back(clean_[evicted]);
        bytes_ -= clean_[evicted].allocated;
        ++evicted;
    }
    clean_.erase(clean_.begin(), clean_.begin() + static_cast<std::ptrdiff_t>(evicted));
    return bytes_ + bytes <= kBudget;
}

void BufferRecycler::Destroy(const std::vector<Held>& doomed) {
    for (const Held& h : doomed) vmaDestroyBuffer(allocator_, h.buffer, h.allocation);
}

}
