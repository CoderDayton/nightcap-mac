// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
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
  kPipeline,
  kAllocate,
  kSubmit,
  kOther,
  kCount,
};
inline constexpr std::size_t kWaitKinds = static_cast<std::size_t>(Wait::kCount);
inline constexpr std::array<const char*, kWaitKinds> kWaitNames{
    "mutex",  "rwlock",       "cond",          "ulock",    "semaphore", "dispatch sync", "once",  "sleep",
    "kevent", "nextDrawable", "gpu wait",      "present queue", "pipeline", "allocate",  "submit",        "other",
};

// What the render thread is in now, by name, for the stall sampler.
inline std::atomic<const char*> g_render_doing{nullptr};
inline thread_local bool t_render_thread = false;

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
  explicit Timed(Wait kind) : kind_(kind), start_ns_(Now()) {
    if (t_render_thread) {
      previous_ = g_render_doing.exchange(kWaitNames[static_cast<std::size_t>(kind)], std::memory_order_relaxed);
    }
  }
  ~Timed() {
    Record(kind_, start_ns_, Now());
    if (t_render_thread) g_render_doing.store(previous_, std::memory_order_relaxed);
  }
  Timed(const Timed&) = delete;
  Timed& operator=(const Timed&) = delete;

  std::uint64_t start_ns() const { return start_ns_; }

 private:
  Wait kind_;
  std::uint64_t start_ns_;
  const char* previous_ = nullptr;
};

// Times one host call by its API name. Its time off the CPU counts as a
// `kind` wait (none for kCount), and with NIGHTCAP_PACING=frames a call over
// NIGHTCAP_PACING_SLOW_CALL_MS prints with its UTC time and thread.
class Call {
 public:
  explicit Call(const char* name, Wait kind = Wait::kCount);
  ~Call();
  Call(const Call&) = delete;
  Call& operator=(const Call&) = delete;

 private:
  const char* name_;
  Wait kind_;
  std::uint64_t start_ns_, cpu_ns_;
  const char* previous_ = nullptr;
};

// Runs f as a Call.
template <typename F>
decltype(auto) Calling(const char* name, Wait kind, F&& f) {
  const Call call(name, kind);
  return f();
}

void EndFrame();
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
