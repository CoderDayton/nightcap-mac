// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>

#include "nightcap/graphics/texture_override.h"

namespace nightcap::graphics::texture {

class BackgroundWorker {
public:
    enum class WhenFull { kDrop, kWait };

    BackgroundWorker(std::string name, std::size_t max_pending_bytes, std::function<void()> after_job = {});
    ~BackgroundWorker();
    BackgroundWorker(const BackgroundWorker&) = delete;
    BackgroundWorker& operator=(const BackgroundWorker&) = delete;

    bool Post(std::function<void()> job, std::size_t bytes, WhenFull when_full);
    void WaitIdle();
    std::uint64_t dropped() const;

    struct Core;

private:
    std::shared_ptr<Core> core_;
    std::thread thread_;
};

class DumpWorker {
public:
    DumpWorker(std::filesystem::path dir, std::size_t max_pending_bytes);
    ~DumpWorker();

    bool enabled() const { return !dir_.empty(); }
    void Submit(const OverrideKey& key, TexelLayout layout, const LevelSnapshot& level);
    void WaitIdle() {
        if (worker_) worker_->WaitIdle();
    }
    std::uint64_t dropped() const { return worker_ ? worker_->dropped() : 0; }

private:
    void Write(const OverrideKey& key, TexelLayout layout, const LevelSnapshot& level);

    std::filesystem::path dir_;
    std::mutex lock_;
    std::set<OverrideKey> dumped_;
    std::optional<BackgroundWorker> worker_;
};

}
