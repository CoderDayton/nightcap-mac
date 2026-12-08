// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>

#include "nightcap/base/result.h"

namespace nightcap::perf {

struct MemoryUsage {
    std::uint64_t resident_bytes = 0;
    std::uint64_t swap_bytes = 0;
    std::uint64_t threads = 0;
    std::uint64_t committed_bytes() const { return resident_bytes + swap_bytes; }
};

std::optional<MemoryUsage> parse_status_memory(std::string_view proc_status_text);
std::optional<MemoryUsage> read_own_memory();
int count_open_descriptors();

struct MemoryWatchOptions {
    std::chrono::milliseconds interval{100};
    std::function<std::optional<MemoryUsage>()> read = read_own_memory;
    std::function<void(const MemoryUsage&, std::uint64_t limit_bytes)> on_exceeded;
};

class MemoryWatch {
public:
    MemoryWatch() = default;
    MemoryWatch(const MemoryWatch&) = delete;
    MemoryWatch& operator=(const MemoryWatch&) = delete;
    MemoryWatch(MemoryWatch&&) = delete;
    MemoryWatch& operator=(MemoryWatch&&) = delete;
    ~MemoryWatch();

    Result<void> start(std::uint64_t limit_bytes, MemoryWatchOptions options = {});
    void stop();
    bool running() const;

private:
    struct Shared;
    static void watch(std::shared_ptr<Shared> shared, std::uint64_t limit_bytes, MemoryWatchOptions options);

    std::shared_ptr<Shared> shared_;
    std::thread thread_;
};

}
