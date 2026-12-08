// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/cpu_cores.h"

#include <gtest/gtest.h>
#include <sched.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <thread>
#include <vector>

namespace nightcap::perf {
namespace {

cpu_set_t Set(std::initializer_list<int> ids) {
    cpu_set_t set;
    CPU_ZERO(&set);
    for (const int id : ids) CPU_SET(static_cast<std::size_t>(id), &set);
    return set;
}

// 0-3 are two fast cores with a sibling each (0+1, 2+3); 4-5 are slow single-thread cores.
const std::vector<HostCpu> kHybrid = {{0, 5'000'000, 0}, {1, 5'000'000, 1}, {2, 5'000'000, 0},
                                      {3, 5'000'000, 1}, {4, 3'000'000, 0}, {5, 3'000'000, 0}};

TEST(CpuCoresTest, FastCoresComeFirstAndSiblingsLast) {
    const cpu_set_t all = Set({0, 1, 2, 3, 4, 5});
    EXPECT_EQ(CpuListText(PickCpus(all, kHybrid, 1)), "0");
    EXPECT_EQ(CpuListText(PickCpus(all, kHybrid, 2)), "0,2");
    EXPECT_EQ(CpuListText(PickCpus(all, kHybrid, 3)), "0,2,4");
    EXPECT_EQ(CpuListText(PickCpus(all, kHybrid, 4)), "0,2,4-5");
    EXPECT_EQ(CpuListText(PickCpus(all, kHybrid, 5)), "0-2,4-5");
}

TEST(CpuCoresTest, OnlyAllowedCpusArePickedAndNeverMoreThanThere) {
    const cpu_set_t some = Set({1, 3, 5});
    // 5 is the only first thread left; then the faster of the siblings.
    EXPECT_EQ(CpuListText(PickCpus(some, kHybrid, 2)), "1,5");
    EXPECT_EQ(CpuListText(PickCpus(some, kHybrid, 99)), "1,3,5");
    const cpu_set_t none = PickCpus(some, kHybrid, 0);
    EXPECT_EQ(CPU_COUNT(&none), 0);
}

TEST(CpuCoresTest, CpusTheHostSaysNothingAboutComeLast) {
    const cpu_set_t all = Set({0, 4, 7});
    EXPECT_EQ(CpuListText(PickCpus(all, kHybrid, 2)), "0,4");
}

TEST(CpuCoresTest, ListTextJoinsRuns) {
    EXPECT_EQ(CpuListText(Set({0, 1, 2, 5, 7, 8})), "0-2,5,7-8");
    EXPECT_EQ(CpuListText(Set({})), "");
}

TEST(CpuCoresTest, AFailedMovePutsEveryThreadBack) {
    const cpu_set_t all = Set({0, 1, 2, 3, 4, 5});
    std::vector<std::string> applied;
    CpuAffinity affinity;
    affinity.read = [&](cpu_set_t& out) {
        out = all;
        return true;
    };
    // Like a thread refusing the set after others moved.
    affinity.apply_to_all_threads = [&](const cpu_set_t& set) {
        applied.push_back(CpuListText(set));
        return applied.size() > 1;
    };
    const auto limit = LimitProcessCpus(2, affinity, kHybrid);
    EXPECT_FALSE(limit);
    EXPECT_EQ(applied, (std::vector<std::string>{"0,2", "0-5"}));
}

TEST(CpuCoresTest, ALimitKeepsTheSetItStartedFrom) {
    const cpu_set_t all = Set({0, 1, 2, 3, 4, 5});
    CpuAffinity affinity;
    affinity.read = [&](cpu_set_t& out) {
        out = all;
        return true;
    };
    affinity.apply_to_all_threads = [](const cpu_set_t&) { return true; };
    const auto limit = LimitProcessCpus(2, affinity, kHybrid);
    ASSERT_TRUE(limit);
    EXPECT_EQ(CpuListText(limit->kept), "0,2");
    EXPECT_EQ(CpuListText(limit->from), "0-5");
}

std::string Affinity(pid_t tid) {
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(tid, sizeof set, &set) != 0) return "unreadable";
    return CpuListText(set);
}

// In a child process, so the test runner keeps its own CPUs.
TEST(CpuCoresDeathTest, EveryThreadMovesAndLaterThreadsInheritTheSet) {
    if (std::thread::hardware_concurrency() < 2) GTEST_SKIP() << "needs 2 CPUs";
    EXPECT_EXIT(
        {
            std::atomic<pid_t> earlier_tid{0};
            std::atomic<bool> done{false};
            std::thread earlier([&] {
                earlier_tid = gettid();
                while (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            });
            while (earlier_tid == 0) std::this_thread::yield();
            const auto limit = LimitProcessCpus(1);
            if (!limit || limit->count != 1) std::exit(2);
            const std::string kept = CpuListText(limit->kept);
            std::string later;
            std::thread([&] { later = Affinity(0); }).join();
            const std::string earlier_set = Affinity(earlier_tid);
            done = true;
            earlier.join();
            std::exit(Affinity(0) == kept && later == kept && earlier_set == kept ? 0 : 3);
        },
        ::testing::ExitedWithCode(0), "");
}

// The restart path: a limited game starting the next Nightcap must hand it the set from before the limit.
TEST(CpuCoresDeathTest, AProcessStartedInsideGetsTheWiderSet) {
    if (std::thread::hardware_concurrency() < 2) GTEST_SKIP() << "needs 2 CPUs";
    EXPECT_EXIT(
        {
            const auto limit = LimitProcessCpus(1);
            if (!limit || limit->count != 1) std::exit(2);
            const std::string wide = CpuListText(limit->from);
            int fds[2];
            if (pipe(fds) != 0) std::exit(3);
            WithThreadCpus(limit->from, [&] {
                if (fork() == 0) {
                    const std::string seen = Affinity(0);
                    (void)!write(fds[1], seen.data(), seen.size());
                    _exit(0);
                }
            });
            close(fds[1]);
            char buffer[256] = {};
            const ssize_t got = read(fds[0], buffer, sizeof buffer - 1);
            const std::string child(buffer, got > 0 ? static_cast<std::size_t>(got) : 0);
            std::exit(child == wide && Affinity(0) == CpuListText(limit->kept) ? 0 : 4);
        },
        ::testing::ExitedWithCode(0), "");
}

}  // namespace
}  // namespace nightcap::perf
