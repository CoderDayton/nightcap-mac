// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dump_worker.h"

#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <optional>
#include <system_error>
#include <utility>

#include "bc_decode.h"
#include "catalog.h"
#include "png_io.h"

namespace nightcap::graphics::texture {

struct BackgroundWorker::Core {
    struct Job {
        std::function<void()> run;
        std::size_t bytes;
    };

    std::string name;
    std::size_t max_pending_bytes;
    std::function<void()> after_job;
    std::mutex lock;
    std::condition_variable changed;
    std::deque<Job> jobs;
    std::size_t pending_bytes = 0;
    bool busy = false;
    bool stop = false;
    std::atomic<std::uint64_t> dropped{0};

    static void Run(const std::shared_ptr<Core>& core) {
        std::unique_lock guard(core->lock);
        for (;;) {
            core->changed.wait(guard, [&] { return !core->jobs.empty() || core->stop; });
            if (core->stop) return;
            Job job = std::move(core->jobs.front());
            core->jobs.pop_front();
            core->busy = true;
            guard.unlock();
            job.run();
            job.run = nullptr;
            guard.lock();
            core->pending_bytes -= std::min(core->pending_bytes, job.bytes);
            if (core->after_job && !core->stop) {
                guard.unlock();
                core->after_job();
                guard.lock();
            }
            core->busy = false;
            core->changed.notify_all();
        }
    }
};

BackgroundWorker::BackgroundWorker(std::string name, std::size_t max_pending_bytes, std::function<void()> after_job)
    : core_(std::make_shared<Core>()) {
    core_->name = std::move(name);
    core_->max_pending_bytes = max_pending_bytes;
    core_->after_job = std::move(after_job);
    thread_ = std::thread([core = core_] { Core::Run(core); });
    pthread_setname_np(thread_.native_handle(), core_->name.substr(0, 15).c_str());
}

BackgroundWorker::~BackgroundWorker() {
    std::deque<Core::Job> abandoned;
    {
        const std::lock_guard guard(core_->lock);
        core_->stop = true;
        abandoned.swap(core_->jobs);
        core_->pending_bytes = 0;
    }
    core_->changed.notify_all();
    if (thread_.get_id() == std::this_thread::get_id()) {
        thread_.detach();
    } else if (thread_.joinable()) {
        thread_.join();
    }
}

bool BackgroundWorker::Post(std::function<void()> job, std::size_t bytes, WhenFull when_full) {
    Core& core = *core_;
    std::unique_lock guard(core.lock);
    const auto fits = [&] { return core.jobs.empty() || core.pending_bytes + bytes <= core.max_pending_bytes; };
    if (!fits()) {
        if (when_full == WhenFull::kDrop) {
            core.dropped.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        core.changed.wait(guard, [&] { return fits() || core.stop; });
    }
    if (core.stop) return false;
    core.pending_bytes += bytes;
    core.jobs.push_back({std::move(job), bytes});
    core.changed.notify_all();
    return true;
}

void BackgroundWorker::WaitIdle() {
    Core& core = *core_;
    std::unique_lock guard(core.lock);
    core.changed.wait(guard, [&] { return (core.jobs.empty() && !core.busy) || core.stop; });
}

std::uint64_t BackgroundWorker::dropped() const { return core_->dropped.load(std::memory_order_relaxed); }

DumpWorker::DumpWorker(std::filesystem::path dir, std::size_t max_pending_bytes) : dir_(std::move(dir)) {
    if (!dir_.empty()) worker_.emplace("nightcap-dump", max_pending_bytes);
}

DumpWorker::~DumpWorker() {
    if (const std::uint64_t dropped = this->dropped(); dropped > 0) {
        std::fprintf(stderr, "  [texture] dump queue was full; %llu textures not dumped\n",
                     static_cast<unsigned long long>(dropped));
    }
}

void DumpWorker::Submit(const OverrideKey& key, TexelLayout layout, const LevelSnapshot& level) {
    if (!enabled() || level.bytes == nullptr || key.width == 0 || key.height == 0) return;
    {
        const std::lock_guard guard(lock_);
        if (!dumped_.insert(key).second) return;
    }
    const std::size_t bytes = level.pitch * Rows(layout, key.height);
    const bool queued = worker_->Post([this, key, layout, level] { Write(key, layout, level); }, bytes,
                                      BackgroundWorker::WhenFull::kDrop);
    if (queued) return;
    const std::lock_guard guard(lock_);
    dumped_.erase(key);
    if (worker_->dropped() == 1) std::fprintf(stderr, "  [texture] dump queue full; dropping dumps until it drains\n");
}

void DumpWorker::Write(const OverrideKey& key, TexelLayout layout, const LevelSnapshot& level) {
    const std::filesystem::path path = dir_ / OverrideFileName(key);
    std::error_code error;
    if (std::filesystem::exists(path, error)) return;
    std::filesystem::create_directories(dir_, error);
    const std::optional<RgbaImage> rgba = ToRgba(layout, key.width, key.height, level.bytes, level.pitch);
    if (!rgba) {
        std::fprintf(stderr, "  [texture] dump failed: %s: the texels could not be read\n", path.c_str());
        return;
    }
    std::filesystem::path partial = path;
    partial += ".partial";
    if (const Result<void> written = WritePng(partial, *rgba); !written) {
        std::fprintf(stderr, "  [texture] dump failed: %s: %s\n", path.c_str(), written.error().message.c_str());
        std::filesystem::remove(partial, error);
        return;
    }
    std::filesystem::rename(partial, path, error);
    if (error) std::fprintf(stderr, "  [texture] dump failed: %s: %s\n", path.c_str(), error.message().c_str());
}

}
