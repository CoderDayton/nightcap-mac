// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <ctime>

namespace nightcap::graphics::pacing {

enum class Wait : std::uint8_t {
    kMutex,
    kRwlock,
    kCond,
    kUlock,
    kSemaphore,
    kDispatchSync,
    kOnce,
    kSleep,
    kKevent,
    kDrawable,
    kGpuWait,
    kPresentQueue,
    kOther,
    kCount,
};
inline constexpr std::size_t kWaitKinds = static_cast<std::size_t>(Wait::kCount);

struct ThreadWaits {
    std::array<std::uint64_t, kWaitKinds> ns{};
    std::array<std::uint32_t, kWaitKinds> count{};
    std::uint64_t timed_out = 0;
    std::uint64_t overshoot_ns = 0;
    std::uint64_t worst_overshoot_ns = 0;
};

inline thread_local ThreadWaits t_waits;

inline std::uint64_t ToNs(const timespec& t) {
    return static_cast<std::uint64_t>(t.tv_sec) * 1'000'000'000ULL + static_cast<std::uint64_t>(t.tv_nsec);
}

inline std::uint64_t Now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return ToNs(t);
}

inline void Record(Wait kind, std::uint64_t start_ns, std::uint64_t end_ns) {
    const auto i = static_cast<std::size_t>(kind);
    t_waits.ns[i] += end_ns - start_ns;
    ++t_waits.count[i];
}

inline void TimedOut(std::uint64_t asked_ns, std::uint64_t took_ns) {
    ++t_waits.timed_out;
    if (took_ns <= asked_ns) return;
    const std::uint64_t over = took_ns - asked_ns;
    t_waits.overshoot_ns += over;
    if (over > t_waits.worst_overshoot_ns) t_waits.worst_overshoot_ns = over;
}

class Timed {
public:
    explicit Timed(Wait kind) : kind_(kind), start_ns_(Now()) {}
    ~Timed() { Record(kind_, start_ns_, Now()); }
    Timed(const Timed&) = delete;
    Timed& operator=(const Timed&) = delete;

    std::uint64_t start_ns() const { return start_ns_; }

private:
    Wait kind_;
    std::uint64_t start_ns_;
};

void EndFrame();
// Starts a new report window now, so the next one leaves out what came before
// (the load into a game).
void RestartWindow();
void GpuDone(std::uint64_t submitted_ns, std::uint64_t fence_ns, std::uint64_t handlers_ns);
void Presented(std::uint64_t queued_ns, std::uint64_t started_ns, std::uint64_t finished_ns);
void DisplayTick(std::int64_t late_ns);

enum class Stat : std::uint8_t { kTickInterval, kTimerLate, kPumpOvershoot, kMainQueueLatency, kCount };
void Sample(Stat stat, std::int64_t ns);

void MainItem(const char* name, std::uint64_t start_ns, std::uint64_t end_ns);
void LateTimer(std::uint64_t due_ns, std::uint64_t now_ns);

class MainScope {
public:
    explicit MainScope(const char* name) : name_(name), start_ns_(Now()) {}
    ~MainScope() { MainItem(name_, start_ns_, Now()); }
    MainScope(const MainScope&) = delete;
    MainScope& operator=(const MainScope&) = delete;

private:
    const char* name_;
    std::uint64_t start_ns_;
};

}
