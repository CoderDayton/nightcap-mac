// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#ifdef NIGHTCAP_DARWIN_FIXTURE_DIR

#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "darwin/generated/abi.h"
#include "mach/mach.h"
#include "nightcap/darwin/core_pinning.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::load_probe;
using testing::probe;
using Port = std::uint32_t;

std::int64_t host_seconds(clockid_t clock) {
    timespec now{};
    clock_gettime(clock, &now);
    return now.tv_sec;
}

class DarwinMach : public ::testing::Test {
protected:
    static void SetUpTestSuite() { linker_ = load_probe("mach_probe"); }

    template <typename F>
    static F fn(const char* name) {
        return probe<F>(linker_, name);
    }

    static int task_info(int flavor, void* out, unsigned* count) {
        return fn<int (*)(int, void*, unsigned*)>("_probe_task_info")(flavor, out, count);
    }
    static int thread_info(Port thread, int flavor, void* out, unsigned* count) {
        return fn<int (*)(Port, int, void*, unsigned*)>("_probe_thread_info")(thread, flavor, out, count);
    }
    static int host_statistics(int flavor, void* out, unsigned* count) {
        return fn<int (*)(int, void*, unsigned*)>("_probe_host_statistics")(flavor, out, count);
    }
    static int host_statistics64(int flavor, void* out, unsigned* count) {
        return fn<int (*)(int, void*, unsigned*)>("_probe_host_statistics64")(flavor, out, count);
    }
    static Port thread_self() { return fn<Port (*)()>("_probe_thread_self")(); }

    static Port create_semaphore(int value) {
        Port semaphore = 0;
        EXPECT_EQ(
            fn<int (*)(Port*, int, int)>("_probe_semaphore_create")(&semaphore, abi::DARWIN_SYNC_POLICY_FIFO, value),
            abi::DARWIN_KERN_SUCCESS);
        return semaphore;
    }
    static int signal(Port s) { return fn<int (*)(Port)>("_probe_semaphore_signal")(s); }
    static int signal_all(Port s) { return fn<int (*)(Port)>("_probe_semaphore_signal_all")(s); }
    static int wait(Port s) { return fn<int (*)(Port)>("_probe_semaphore_wait")(s); }
    static int timed_wait(Port s, unsigned sec, int nsec) {
        return fn<int (*)(Port, unsigned, int)>("_probe_semaphore_timedwait")(s, sec, nsec);
    }
    static int destroy(Port s) { return fn<int (*)(Port)>("_probe_semaphore_destroy")(s); }

    static loader::Linker* linker_;
};

loader::Linker* DarwinMach::linker_ = nullptr;

TEST_F(DarwinMach, SelfPortsAreStable) {
    const Port task = fn<Port (*)()>("_probe_task_self")();
    EXPECT_NE(task, 0u);
    const Port host = fn<Port (*)()>("_probe_host_self")();
    EXPECT_NE(host, 0u);
    EXPECT_EQ(fn<Port (*)()>("_probe_host_self")(), host);
    const Port thread = thread_self();
    EXPECT_NE(thread, 0u);
    EXPECT_EQ(thread_self(), thread);
    EXPECT_EQ(fn<Port (*)()>("_probe_pthread_port")(), thread);

    const auto deallocate = fn<int (*)(Port)>("_probe_deallocate");
    EXPECT_EQ(deallocate(thread), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(deallocate(0), abi::DARWIN_KERN_SUCCESS) << "MACH_PORT_NULL is not an error";
    EXPECT_EQ(deallocate(0x7f0003), abi::DARWIN_KERN_INVALID_NAME);

    Port other = 0;
    std::thread([&] {
        attach_thread();
        other = thread_self();
    }).join();
    EXPECT_NE(other, 0u);
    EXPECT_NE(other, thread);
    abi::thread_basic_info info{};
    unsigned count = abi::DARWIN_THREAD_BASIC_INFO_COUNT;
    EXPECT_EQ(thread_info(other, abi::DARWIN_THREAD_BASIC_INFO, &info, &count), abi::DARWIN_MACH_SEND_INVALID_DEST)
        << "an exited thread's port is dead";
}

TEST_F(DarwinMach, TaskInfoReportsMemory) {
    abi::task_basic_info_64 basic{};
    unsigned count = abi::DARWIN_TASK_BASIC_INFO_64_COUNT;
    ASSERT_EQ(task_info(abi::DARWIN_TASK_BASIC_INFO_64, &basic, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(count, static_cast<unsigned>(abi::DARWIN_TASK_BASIC_INFO_64_COUNT));
    // Packed fields are copied out: gtest binds references, and these are only 4-aligned.
    const std::uint64_t resident = basic.resident_size, virtual_size = basic.virtual_size;
    EXPECT_GT(resident, 0u);
    EXPECT_GT(virtual_size, resident);

    abi::mach_task_basic_info mach{};
    count = abi::DARWIN_MACH_TASK_BASIC_INFO_COUNT;
    ASSERT_EQ(task_info(abi::DARWIN_MACH_TASK_BASIC_INFO, &mach, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_GE(std::uint64_t{mach.resident_size_max}, std::uint64_t{mach.resident_size});

    // The client's footprint query passes the full count.
    abi::task_vm_info vm{};
    count = abi::DARWIN_TASK_VM_INFO_COUNT;
    ASSERT_EQ(task_info(abi::DARWIN_TASK_VM_INFO, &vm, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(count, static_cast<unsigned>(abi::DARWIN_TASK_VM_INFO_COUNT));
    EXPECT_GT(std::uint64_t{vm.phys_footprint}, 0u);
    EXPECT_EQ(std::int32_t{vm.page_size}, sysconf(_SC_PAGESIZE));

    // An older caller gets the revision it asked for and nothing past it.
    abi::task_vm_info old{};
    std::memset(&old, 0xab, sizeof old);
    count = abi::DARWIN_TASK_VM_INFO_REV0_COUNT + 1;
    ASSERT_EQ(task_info(abi::DARWIN_TASK_VM_INFO, &old, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(count, static_cast<unsigned>(abi::DARWIN_TASK_VM_INFO_REV0_COUNT));
    EXPECT_EQ(std::uint64_t{old.phys_footprint}, 0xababababababababu) << "phys_footprint is past revision 0";

    count = 4;
    EXPECT_EQ(task_info(abi::DARWIN_TASK_VM_INFO, &vm, &count), abi::DARWIN_KERN_INVALID_ARGUMENT);
    EXPECT_EQ(task_info(12345, &vm, &count), abi::DARWIN_KERN_INVALID_ARGUMENT);
}

TEST_F(DarwinMach, ThreadInfoCountsTheCallersTime) {
    const Port self = thread_self();
    abi::thread_basic_info before{};
    unsigned count = abi::DARWIN_THREAD_BASIC_INFO_COUNT;
    ASSERT_EQ(thread_info(self, abi::DARWIN_THREAD_BASIC_INFO, &before, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(before.run_state, abi::DARWIN_TH_STATE_RUNNING);
    // Spin on this thread's own CPU clock: a busy runner can give 30 ms of wall time less than 10 ms of CPU.
    const auto cpu_micros = [] {
        timespec now{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
        return std::int64_t{now.tv_sec} * 1'000'000 + now.tv_nsec / 1'000;
    };
    const std::int64_t start = cpu_micros();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    volatile std::uint64_t spin = 0;
    while (cpu_micros() - start < 15'000 && std::chrono::steady_clock::now() < deadline) spin = spin + 1;
    abi::thread_basic_info after{};
    ASSERT_EQ(thread_info(self, abi::DARWIN_THREAD_BASIC_INFO, &after, &count), abi::DARWIN_KERN_SUCCESS);
    const auto micros = [](const abi::thread_basic_info& i) {
        return (std::int64_t{i.user_time.seconds} + i.system_time.seconds) * 1'000'000 + i.user_time.microseconds +
               i.system_time.microseconds;
    };
    EXPECT_GE(micros(after) - micros(before), 10'000);

    abi::thread_identifier_info id{};
    count = abi::DARWIN_THREAD_IDENTIFIER_INFO_COUNT;
    ASSERT_EQ(thread_info(self, abi::DARWIN_THREAD_IDENTIFIER_INFO, &id, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(id.thread_id, static_cast<std::uint64_t>(gettid()));
    EXPECT_EQ(thread_info(0x7f0003, abi::DARWIN_THREAD_BASIC_INFO, &after, &count), abi::DARWIN_MACH_SEND_INVALID_DEST);
}

// Crashpad's handler snapshots the crashed client's threads through task_threads.
TEST_F(DarwinMach, ThreadInfoReadsAnotherProcesssThreads) {
    int ready[2];
    ASSERT_EQ(pipe(ready), 0);
    const pid_t child = fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        prctl(PR_SET_NAME, "nc-crashed");
        (void)!write(ready[1], "x", 1);
        pause();
        _exit(0);
    }
    char byte = 0;
    ASSERT_EQ(read(ready[0], &byte, 1), 1);
    close(ready[0]);
    close(ready[1]);
    // The child may still be between write() and pause(); wait until it sleeps.
    for (int i = 0; i < 200; ++i) {
        std::ifstream stat("/proc/" + std::to_string(child) + "/stat");
        const std::string text((std::istreambuf_iterator<char>(stat)), std::istreambuf_iterator<char>());
        const std::size_t close_paren = text.rfind(')');
        if (close_paren != std::string::npos && close_paren + 2 < text.size() && text[close_paren + 2] == 'S') break;
        usleep(10'000);
    }
    const Port thread = mach::other_thread_port(child);
    ASSERT_NE(thread, 0u);

    abi::thread_basic_info basic{};
    unsigned count = abi::DARWIN_THREAD_BASIC_INFO_COUNT;
    EXPECT_EQ(thread_info(thread, abi::DARWIN_THREAD_BASIC_INFO, &basic, &count), abi::DARWIN_KERN_SUCCESS);
    abi::thread_identifier_info id{};
    count = abi::DARWIN_THREAD_IDENTIFIER_INFO_COUNT;
    EXPECT_EQ(thread_info(thread, abi::DARWIN_THREAD_IDENTIFIER_INFO, &id, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(id.thread_id, static_cast<std::uint64_t>(child));
    abi::thread_extended_info extended{};
    count = abi::DARWIN_THREAD_EXTENDED_INFO_COUNT;
    EXPECT_EQ(thread_info(thread, abi::DARWIN_THREAD_EXTENDED_INFO, &extended, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_STREQ(extended.pth_name, "nc-crashed");
    EXPECT_EQ(extended.pth_run_state, abi::DARWIN_TH_STATE_WAITING);

    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
}

TEST_F(DarwinMach, HostStatisticsFollowRevisions) {
    abi::vm_statistics vm{};
    unsigned count = abi::DARWIN_HOST_VM_INFO_COUNT;
    ASSERT_EQ(host_statistics(abi::DARWIN_HOST_VM_INFO, &vm, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(count, static_cast<unsigned>(abi::DARWIN_HOST_VM_INFO_COUNT));
    EXPECT_GT(vm.free_count, 0u);
    count = 5;
    EXPECT_EQ(host_statistics(abi::DARWIN_HOST_VM_INFO, &vm, &count), abi::DARWIN_KERN_FAILURE);

    // The client passes both of these counts.
    for (const int asked :
         {abi::DARWIN_HOST_VM_INFO64_REV1_COUNT, abi::DARWIN_HOST_VM_INFO64_REV2_COUNT,
          abi::DARWIN_HOST_VM_INFO64_COUNT}) {
        abi::vm_statistics64 vm64{};
        count = static_cast<unsigned>(asked);
        ASSERT_EQ(host_statistics64(abi::DARWIN_HOST_VM_INFO64, &vm64, &count), abi::DARWIN_KERN_SUCCESS);
        EXPECT_EQ(count, static_cast<unsigned>(asked));
        EXPECT_GT(vm64.free_count + vm64.active_count + vm64.inactive_count, 0u);
    }

    abi::host_cpu_load_info load{};
    count = abi::DARWIN_HOST_CPU_LOAD_INFO_COUNT;
    ASSERT_EQ(host_statistics64(abi::DARWIN_HOST_CPU_LOAD_INFO, &load, &count), abi::DARWIN_KERN_SUCCESS);
    EXPECT_GT(load.cpu_ticks[abi::DARWIN_CPU_STATE_IDLE] + load.cpu_ticks[abi::DARWIN_CPU_STATE_USER], 0u);

    unsigned cpus = 0, words = 0;
    void* info = nullptr;
    ASSERT_EQ(fn<int (*)(int, unsigned*, void**, unsigned*)>("_probe_processor_info")(
                  abi::DARWIN_PROCESSOR_CPU_LOAD_INFO, &cpus, &info, &words),
              abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(cpus, static_cast<unsigned>(sysconf(_SC_NPROCESSORS_CONF)));
    EXPECT_EQ(words, cpus * abi::DARWIN_PROCESSOR_CPU_LOAD_INFO_COUNT);
    const auto* rows = static_cast<const abi::processor_cpu_load_info*>(info);
    std::uint64_t idle = 0;
    for (unsigned i = 0; i < cpus; ++i) idle += rows[i].cpu_ticks[abi::DARWIN_CPU_STATE_IDLE];
    EXPECT_GT(idle, 0u);
    // As the client frees it: the size it passes is the word count.
    EXPECT_EQ(fn<int (*)(std::uintptr_t, std::uintptr_t)>("_probe_vm_deallocate")(
                  reinterpret_cast<std::uintptr_t>(info), words),
              abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinMach, ACpuLimitListsOnlyTheCpusTheGameMayUse) {
    struct Clear {
        ~Clear() { nightcap::darwin::SetReportedCpuLimit(0); }
    } clear;
    nightcap::darwin::SetReportedCpuLimit(1);
    unsigned cpus = 0, words = 0;
    void* info = nullptr;
    ASSERT_EQ(fn<int (*)(int, unsigned*, void**, unsigned*)>("_probe_processor_info")(
                  abi::DARWIN_PROCESSOR_CPU_LOAD_INFO, &cpus, &info, &words),
              abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(cpus, 1u);
    EXPECT_EQ(words, abi::DARWIN_PROCESSOR_CPU_LOAD_INFO_COUNT);
    EXPECT_EQ(fn<int (*)(std::uintptr_t, std::uintptr_t)>("_probe_vm_deallocate")(
                  reinterpret_cast<std::uintptr_t>(info), words),
              abi::DARWIN_KERN_SUCCESS);
}

TEST_F(DarwinMach, ClocksAndPages) {
    abi::mach_timespec now{};
    const auto clock = fn<int (*)(int, abi::mach_timespec*)>("_probe_clock");
    ASSERT_EQ(clock(abi::DARWIN_CALENDAR_CLOCK, &now), abi::DARWIN_KERN_SUCCESS);
    EXPECT_NEAR(static_cast<double>(now.tv_sec), static_cast<double>(host_seconds(CLOCK_REALTIME)), 2.0);
    ASSERT_EQ(clock(abi::DARWIN_SYSTEM_CLOCK, &now), abi::DARWIN_KERN_SUCCESS);
    EXPECT_NEAR(static_cast<double>(now.tv_sec), static_cast<double>(host_seconds(CLOCK_MONOTONIC_RAW)), 2.0);
    EXPECT_EQ(clock(7, &now), abi::DARWIN_KERN_INVALID_ARGUMENT);

    const auto page = static_cast<unsigned long>(sysconf(_SC_PAGESIZE));
    EXPECT_EQ(fn<unsigned long (*)()>("_probe_vm_page_size")(), page);
    unsigned long size = 0;
    ASSERT_EQ(fn<int (*)(unsigned long*)>("_probe_host_page_size")(&size), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(size, page);

    const auto allocate = fn<int (*)(std::uintptr_t*, std::uintptr_t, int)>("_probe_vm_allocate");
    const auto deallocate = fn<int (*)(std::uintptr_t, std::uintptr_t)>("_probe_vm_deallocate");
    std::uintptr_t address = 0;
    ASSERT_EQ(allocate(&address, 3 * page - 5, abi::DARWIN_VM_FLAGS_ANYWHERE), abi::DARWIN_KERN_SUCCESS);
    ASSERT_NE(address, 0u);
    EXPECT_EQ(address % page, 0u);
    auto* bytes = reinterpret_cast<unsigned char*>(address);
    EXPECT_EQ(bytes[0] | bytes[3 * page - 1], 0) << "zero-filled";
    bytes[3 * page - 1] = 1;
    std::uintptr_t fixed = address;
    EXPECT_EQ(allocate(&fixed, page, abi::DARWIN_VM_FLAGS_FIXED), abi::DARWIN_KERN_NO_SPACE) << "already mapped";
    EXPECT_EQ(deallocate(address, 3 * page), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(allocate(&fixed, page, abi::DARWIN_VM_FLAGS_FIXED), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(fixed, address);
    EXPECT_EQ(deallocate(fixed, page), abi::DARWIN_KERN_SUCCESS);

    const auto message = fn<const char* (*)(int)>("_probe_error_string");
    EXPECT_STREQ(message(abi::DARWIN_KERN_INVALID_ARGUMENT), "(os/kern) invalid argument");
    EXPECT_STREQ(message(0x4321), "unknown error code");
}

TEST_F(DarwinMach, SemaphoresCountAndPoll) {
    const Port s = create_semaphore(1);
    EXPECT_EQ(timed_wait(s, 0, 0), abi::DARWIN_KERN_SUCCESS) << "takes the initial count";
    EXPECT_EQ(timed_wait(s, 0, 0), abi::DARWIN_KERN_OPERATION_TIMED_OUT) << "a zero wait polls";
    EXPECT_EQ(signal(s), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(wait(s), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(signal_all(s), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(timed_wait(s, 0, 0), abi::DARWIN_KERN_OPERATION_TIMED_OUT) << "signal_all with no waiters keeps nothing";

    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(timed_wait(s, 0, 50'000'000), abi::DARWIN_KERN_OPERATION_TIMED_OUT);
    EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(45));
    EXPECT_EQ(timed_wait(s, 0, 1'000'000'000), abi::DARWIN_KERN_INVALID_VALUE);

    Port bad = 0;
    EXPECT_EQ(fn<int (*)(Port*, int, int)>("_probe_semaphore_create")(&bad, abi::DARWIN_SYNC_POLICY_FIFO, -1),
              abi::DARWIN_KERN_INVALID_ARGUMENT);
    EXPECT_EQ(destroy(s), abi::DARWIN_KERN_SUCCESS);
    EXPECT_EQ(signal(s), abi::DARWIN_KERN_INVALID_ARGUMENT) << "a destroyed name is gone";
    EXPECT_EQ(destroy(s), abi::DARWIN_KERN_INVALID_ARGUMENT);
}

TEST_F(DarwinMach, SemaphoresWakeWaiters) {
    const Port s = create_semaphore(0);
    constexpr int kWaiters = 3;
    std::atomic<int> started = 0, woken = 0;
    std::vector<std::thread> waiters;
    for (int i = 0; i < kWaiters; ++i) {
        waiters.emplace_back([&] {
            attach_thread();
            ++started;
            if (wait(s) == abi::DARWIN_KERN_SUCCESS) ++woken;
        });
    }
    while (started < kWaiters) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(signal(s), abi::DARWIN_KERN_SUCCESS);
    while (woken < 1) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(woken, 1) << "one signal wakes one waiter";
    EXPECT_EQ(signal_all(s), abi::DARWIN_KERN_SUCCESS);
    for (std::thread& t : waiters) t.join();
    EXPECT_EQ(woken, kWaiters);
    EXPECT_EQ(timed_wait(s, 0, 0), abi::DARWIN_KERN_OPERATION_TIMED_OUT) << "no count left over";

    std::atomic<int> result = -1;
    std::thread blocked([&] {
        attach_thread();
        result = wait(s);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(destroy(s), abi::DARWIN_KERN_SUCCESS);
    blocked.join();
    EXPECT_EQ(result, abi::DARWIN_KERN_TERMINATED);
}

TEST_F(DarwinMach, SemaphoresUnderLoad) {
    const Port s = create_semaphore(0);
    constexpr int kPerThread = 20'000;
    std::thread consumer([&] {
        attach_thread();
        for (int i = 0; i < 2 * kPerThread; ++i) ASSERT_EQ(wait(s), abi::DARWIN_KERN_SUCCESS);
    });
    std::vector<std::thread> producers;
    for (int t = 0; t < 2; ++t) {
        producers.emplace_back([&] {
            attach_thread();
            for (int i = 0; i < kPerThread; ++i) signal(s);
        });
    }
    for (std::thread& t : producers) t.join();
    consumer.join();
    EXPECT_EQ(timed_wait(s, 0, 0), abi::DARWIN_KERN_OPERATION_TIMED_OUT) << "every signal consumed exactly once";
    EXPECT_EQ(destroy(s), abi::DARWIN_KERN_SUCCESS);
}

char process_state(pid_t pid) {
    std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
    std::string line;
    std::getline(stat, line);
    const std::size_t end = line.rfind(')');
    return end != std::string::npos && end + 2 < line.size() ? line[end + 2] : 0;
}

void reap(pid_t child) {
    ::kill(child, SIGKILL);
    int status = 0;
    while (::waitpid(child, &status, __WALL) == child && !WIFEXITED(status) && !WIFSIGNALED(status)) {
    }
}

// vfork's parent waits uninterruptibly, so it is still running when task_suspend stops waiting for it. It
// stops once the vfork child exits, and resuming must let it go then.
TEST_F(DarwinMach, AThreadThatStopsLateIsReleasedWhenItDoes) {
    int done[2];
    ASSERT_EQ(::pipe(done), 0);
    const pid_t child = ::fork();
    if (child == 0) {
        ::close(done[0]);
        if (::vfork() == 0) {
            ::usleep(1'500'000);
            ::_exit(0);
        }
        [[maybe_unused]] const ssize_t written = ::write(done[1], "x", 1);
        ::_exit(0);
    }
    ::close(done[1]);
    for (int i = 0; i < 200 && process_state(child) != 'D'; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    ASSERT_EQ(process_state(child), 'D');
    const Port task = nightcap::darwin::mach::task_port(child);
    ASSERT_EQ(fn<int (*)(Port)>("_probe_task_suspend")(task), abi::DARWIN_KERN_SUCCESS);
    ASSERT_EQ(fn<int (*)(Port)>("_probe_task_resume")(task), abi::DARWIN_KERN_SUCCESS);
    pollfd ready{done[0], POLLIN, 0};
    EXPECT_EQ(::poll(&ready, 1, 5000), 1) << "the thread stayed stopped";
    reap(child);
    ::close(done[0]);
}

std::atomic<int> g_counted{0};
int g_report = -1;

void count_signal(int) { g_counted.fetch_add(1, std::memory_order_relaxed); }

void report_count(int) {
    const int counted = g_counted.load();
    [[maybe_unused]] const ssize_t written = ::write(g_report, &counted, sizeof counted);
    ::_exit(0);
}

// A signal that arrives between task_suspend's seize and its interrupt stops the thread to take it, and
// resuming must hand it back. Queued signals are never merged, so a lost one shows in the count.
TEST_F(DarwinMach, ASignalCaughtBySuspendIsStillDelivered) {
    int report[2];
    ASSERT_EQ(::pipe(report), 0);
    const pid_t child = ::fork();
    if (child == 0) {
        g_report = report[1];
        struct sigaction action{};
        action.sa_handler = count_signal;
        ::sigaction(SIGRTMIN, &action, nullptr);
        action.sa_handler = report_count;
        ::sigaction(SIGRTMIN + 1, &action, nullptr);
        sigset_t none;
        sigemptyset(&none);
        ::sigprocmask(SIG_SETMASK, &none, nullptr);
        const int ready = -1;
        [[maybe_unused]] const ssize_t written = ::write(report[1], &ready, sizeof ready);
        for (;;) ::pause();
    }
    int counted = 0;
    ASSERT_EQ(::read(report[0], &counted, sizeof counted), static_cast<ssize_t>(sizeof counted));
    const Port task = nightcap::darwin::mach::task_port(child);
    std::atomic<bool> stop{false};
    int sent = 0;
    std::thread sender([&] {
        while (!stop.load()) {
            if (::sigqueue(child, SIGRTMIN, sigval{}) == 0) ++sent;
            std::this_thread::sleep_for(std::chrono::microseconds(5));
        }
    });
    int failed = 0;
    for (int i = 0; i < 1000 && failed == 0; ++i) {
        failed = fn<int (*)(Port)>("_probe_task_suspend")(task);
        if (failed == 0) failed = fn<int (*)(Port)>("_probe_task_resume")(task);
    }
    stop = true;
    sender.join();
    EXPECT_EQ(failed, 0);
    ::sigqueue(child, SIGRTMIN + 1, sigval{});
    pollfd ready{report[0], POLLIN, 0};
    ASSERT_EQ(::poll(&ready, 1, 5000), 1) << "the child stayed stopped";
    ASSERT_EQ(::read(report[0], &counted, sizeof counted), static_cast<ssize_t>(sizeof counted));
    EXPECT_EQ(counted, sent);
    reap(child);
    ::close(report[0]);
    ::close(report[1]);
}

}  // namespace
}  // namespace nightcap::darwin

#endif
