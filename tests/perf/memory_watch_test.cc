// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/memory_watch.h"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace nightcap::perf {
namespace {

using namespace std::chrono_literals;

constexpr std::uint64_t kMebibyte = 1024 * 1024;

bool wait_until(const std::function<bool()>& done, std::chrono::milliseconds wait = 5s) {
    const auto deadline = std::chrono::steady_clock::now() + wait;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

TEST(ParseStatusMemoryTest, ReadsTheFields) {
    const auto usage = parse_status_memory(
        "Name:\tnightcap\nVmPeak:\t  999 kB\nVmRSS:\t    2048 kB\nVmSwap:\t      10 kB\nThreads:\t17\n");
    ASSERT_TRUE(usage);
    EXPECT_EQ(usage->resident_bytes, 2048u * 1024);
    EXPECT_EQ(usage->swap_bytes, 10u * 1024);
    EXPECT_EQ(usage->threads, 17u);
    EXPECT_EQ(usage->committed_bytes(), 2058u * 1024);
}

TEST(ParseStatusMemoryTest, SwapAndThreadsAreOptional) {
    const auto usage = parse_status_memory("VmRSS: 4 kB");
    ASSERT_TRUE(usage);
    EXPECT_EQ(usage->resident_bytes, 4096u);
    EXPECT_EQ(usage->swap_bytes, 0u);
    EXPECT_EQ(usage->threads, 0u);
}

TEST(ParseStatusMemoryTest, ResidentIsRequired) {
    EXPECT_FALSE(parse_status_memory(""));
    EXPECT_FALSE(parse_status_memory("VmSwap:\t1 kB\nThreads:\t2\n"));
}

TEST(ParseStatusMemoryTest, FieldsOnlyCountAtTheStartOfALine) {
    EXPECT_FALSE(parse_status_memory("Name:\tx VmRSS: 5 kB\n"));
    EXPECT_FALSE(parse_status_memory(" VmRSS:\t5 kB\n"));
    const auto usage = parse_status_memory("VmRSS:\t5 kB\nName:\tVmSwap: junk\nX Threads: no\n");
    ASSERT_TRUE(usage);
    EXPECT_EQ(usage->swap_bytes, 0u);
    EXPECT_EQ(usage->threads, 0u);
}

TEST(ParseStatusMemoryTest, RejectsMalformedSizes) {
    for (const char* text :
         {"VmRSS:\t5\n", "VmRSS:\tkB\n", "VmRSS:\t5 MB\n", "VmRSS:\t-5 kB\n", "VmRSS:\t5 kB x\n", "VmRSS:\t5kBx\n",
          "VmRSS:\t\n"}) {
        EXPECT_FALSE(parse_status_memory(text)) << text;
    }
    EXPECT_TRUE(parse_status_memory("VmRSS:5kB"));
    EXPECT_TRUE(parse_status_memory("VmRSS: \t5 \tkB \t\nThreads:1"));
}

TEST(ParseStatusMemoryTest, MalformedSwapIsRejectedButMalformedThreadsIsZero) {
    EXPECT_FALSE(parse_status_memory("VmRSS:\t5 kB\nVmSwap:\tlots\n"));
    EXPECT_FALSE(parse_status_memory("VmRSS:\t5 kB\nVmSwap:\t3\n"));
    const auto usage = parse_status_memory("VmRSS:\t5 kB\nThreads:\tmany\n");
    ASSERT_TRUE(usage);
    EXPECT_EQ(usage->threads, 0u);
}

TEST(ParseStatusMemoryTest, RejectsOverflow) {
    const std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
    EXPECT_FALSE(parse_status_memory("VmRSS:\t" + std::to_string(max) + "0 kB\n"));
    EXPECT_FALSE(parse_status_memory("VmRSS:\t" + std::to_string(max / 1024 + 1) + " kB\n"));
    EXPECT_TRUE(parse_status_memory("VmRSS:\t" + std::to_string(max / 1024) + " kB\n"));
    const std::string half = std::to_string(max / 1024 / 2 + 1);
    EXPECT_FALSE(parse_status_memory("VmRSS:\t" + half + " kB\nVmSwap:\t" + half + " kB\n"));
}

TEST(ReadOwnMemoryTest, ReadsThisProcess) {
    const auto usage = read_own_memory();
    ASSERT_TRUE(usage);
    EXPECT_GT(usage->resident_bytes, 0u);
    EXPECT_GE(usage->threads, 1u);
}

TEST(CountOpenDescriptorsTest, CountsANewDescriptor) {
    const int before = count_open_descriptors();
    ASSERT_GE(before, 3);
    const int extra = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    ASSERT_GE(extra, 0);
    EXPECT_EQ(count_open_descriptors(), before + 1);
    ::close(extra);
    EXPECT_EQ(count_open_descriptors(), before);
}

TEST(MemoryWatchTest, StartErrors) {
    MemoryWatch watch;
    const auto zero = watch.start(0);
    ASSERT_FALSE(zero);
    EXPECT_EQ(zero.error().message, "memory watch needs a non-zero limit");
    MemoryWatchOptions options;
    options.read = [] { return std::optional<MemoryUsage>(); };
    ASSERT_TRUE(watch.start(1, options));
    EXPECT_TRUE(watch.running());
    const auto twice = watch.start(1, options);
    ASSERT_FALSE(twice);
    EXPECT_EQ(twice.error().message, "memory watch is already running");
    watch.stop();
    EXPECT_FALSE(watch.running());
}

TEST(MemoryWatchTest, FiresOnceAtTheLimitAndEnds) {
    std::atomic<int> reads{0};
    std::atomic<int> fired{0};
    std::mutex mutex;
    MemoryUsage seen;
    std::uint64_t seen_limit = 0;
    MemoryWatchOptions options;
    options.interval = 1ms;
    options.read = [&] {
        const int n = ++reads;
        MemoryUsage usage;
        usage.resident_bytes = static_cast<std::uint64_t>(n) * kMebibyte;
        usage.swap_bytes = kMebibyte;
        return std::optional<MemoryUsage>(usage);
    };
    options.on_exceeded = [&](const MemoryUsage& usage, std::uint64_t limit) {
        const std::lock_guard lock(mutex);
        seen = usage;
        seen_limit = limit;
        ++fired;
    };
    MemoryWatch watch;
    ASSERT_TRUE(watch.start(4 * kMebibyte, options));
    ASSERT_TRUE(wait_until([&] { return !watch.running(); }));
    std::this_thread::sleep_for(20ms);
    EXPECT_EQ(fired.load(), 1);
    EXPECT_EQ(reads.load(), 3);
    const std::lock_guard lock(mutex);
    EXPECT_EQ(seen.committed_bytes(), 4 * kMebibyte);
    EXPECT_EQ(seen_limit, 4 * kMebibyte);
}

TEST(MemoryWatchTest, SkipsFailedReads) {
    std::atomic<int> reads{0};
    std::atomic<int> fired{0};
    MemoryWatchOptions options;
    options.interval = 1ms;
    options.read = [&]() -> std::optional<MemoryUsage> {
        if (++reads < 5) return std::nullopt;
        MemoryUsage usage;
        usage.resident_bytes = 10;
        return usage;
    };
    options.on_exceeded = [&](const MemoryUsage&, std::uint64_t) { ++fired; };
    MemoryWatch watch;
    ASSERT_TRUE(watch.start(10, options));
    ASSERT_TRUE(wait_until([&] { return fired.load() == 1; }));
    EXPECT_EQ(reads.load(), 5);
}

TEST(MemoryWatchTest, StopIsPromptAndRestartable) {
    std::atomic<int> reads{0};
    MemoryWatchOptions options;
    options.interval = 10s;
    options.read = [&] {
        ++reads;
        return std::optional<MemoryUsage>(MemoryUsage{});
    };
    options.on_exceeded = [](const MemoryUsage&, std::uint64_t) {};
    MemoryWatch watch;
    watch.stop();
    ASSERT_TRUE(watch.start(kMebibyte, options));
    ASSERT_TRUE(wait_until([&] { return reads.load() == 1; }));
    auto began = std::chrono::steady_clock::now();
    watch.stop();
    EXPECT_LT(std::chrono::steady_clock::now() - began, 1s);
    EXPECT_FALSE(watch.running());
    watch.stop();
    ASSERT_TRUE(watch.start(kMebibyte, options));
    EXPECT_TRUE(watch.running());
    ASSERT_TRUE(wait_until([&] { return reads.load() == 2; }));
    began = std::chrono::steady_clock::now();
    watch.stop();
    EXPECT_LT(std::chrono::steady_clock::now() - began, 1s);
}

TEST(MemoryWatchTest, RestartsAfterFiring) {
    std::atomic<int> fired{0};
    MemoryWatchOptions options;
    options.interval = 1ms;
    options.read = [] {
        MemoryUsage usage;
        usage.resident_bytes = 100;
        return std::optional<MemoryUsage>(usage);
    };
    options.on_exceeded = [&](const MemoryUsage&, std::uint64_t) { ++fired; };
    MemoryWatch watch;
    ASSERT_TRUE(watch.start(50, options));
    ASSERT_TRUE(wait_until([&] { return fired.load() == 1 && !watch.running(); }));
    ASSERT_TRUE(watch.start(50, options));
    ASSERT_TRUE(wait_until([&] { return fired.load() == 2; }));
}

TEST(MemoryWatchTest, TheCallbackMayDestroyTheWatch) {
    std::atomic<bool> destroyed{false};
    auto watch = std::make_unique<MemoryWatch>();
    MemoryWatchOptions options;
    options.interval = 1ms;
    options.read = [] {
        MemoryUsage usage;
        usage.resident_bytes = 100;
        return std::optional<MemoryUsage>(usage);
    };
    options.on_exceeded = [&](const MemoryUsage&, std::uint64_t) {
        watch.reset();
        destroyed = true;
    };
    ASSERT_TRUE(watch->start(50, options));
    ASSERT_TRUE(wait_until([&] { return destroyed.load(); }));
    std::this_thread::sleep_for(20ms);
    EXPECT_EQ(watch, nullptr);
}

TEST(MemoryWatchTest, TheDestructorStops) {
    std::atomic<int> reads{0};
    const auto began = std::chrono::steady_clock::now();
    {
        MemoryWatch watch;
        MemoryWatchOptions options;
        options.interval = 10s;
        options.read = [&] {
            ++reads;
            return std::optional<MemoryUsage>();
        };
        ASSERT_TRUE(watch.start(kMebibyte, options));
        ASSERT_TRUE(wait_until([&] { return reads.load() == 1; }));
    }
    EXPECT_LT(std::chrono::steady_clock::now() - began, 5s);
}

TEST(MemoryWatchDeathTest, TheDefaultActionReportsAndExits137) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(
        {
            MemoryWatch watch;
            MemoryWatchOptions options;
            options.interval = 1ms;
            options.read = [] {
                MemoryUsage usage;
                usage.resident_bytes = 3 * kMebibyte;
                usage.swap_bytes = kMebibyte;
                return std::optional<MemoryUsage>(usage);
            };
            if (watch.start(2 * kMebibyte, options)) std::this_thread::sleep_for(10s);
            std::_Exit(1);
        },
        ::testing::ExitedWithCode(137),
        "^\\[memory\\] limit exceeded: RSS\\+swap=4 MiB, limit=2 MiB; terminating Nightcap with exit 137\n$");
}

}
}
