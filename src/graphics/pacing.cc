// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/graphics/pacing.h"

#include <fcntl.h>
#include <pthread.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace nightcap::graphics::pacing {
namespace {

constexpr std::uint64_t kWindowNs = 60'000'000'000ULL;
constexpr double kDefaultLateMs = 12.5;

constexpr const std::array<const char*, kWaitKinds>& kNames = kWaitNames;

struct Sums {
  std::uint64_t frames = 0;
  double wall = 0, cpu = 0, rest = 0, involuntary = 0, voluntary = 0, minor = 0, major = 0;
  double timed_out = 0, overshoot = 0;
  std::array<double, kWaitKinds> waits{}, counts{};

  void Add(double wall_ns, double cpu_ns, double rest_ns, const ThreadWaits& w, const rusage& d) {
    ++frames;
    wall += wall_ns;
    cpu += cpu_ns;
    rest += rest_ns;
    involuntary += static_cast<double>(d.ru_nivcsw);
    voluntary += static_cast<double>(d.ru_nvcsw);
    minor += static_cast<double>(d.ru_minflt);
    major += static_cast<double>(d.ru_majflt);
    timed_out += static_cast<double>(w.timed_out);
    overshoot += static_cast<double>(w.overshoot_ns);
    for (std::size_t i = 0; i < kWaitKinds; ++i) {
      waits[i] += static_cast<double>(w.ns[i]);
      counts[i] += w.count[i];
    }
  }
};

struct Peak {
  std::uint64_t count = 0;
  double sum = 0, worst = 0;
  void Add(double ns) {
    ++count;
    sum += ns;
    worst = std::max(worst, ns);
  }
  double Mean() const { return count == 0 ? 0 : sum / static_cast<double>(count); }
};

struct Spread {
  std::uint64_t count = 0, over_500us = 0;
  double sum = 0, squares = 0, worst = 0;
  void Add(double ns) {
    ++count;
    sum += ns;
    squares += ns * ns;
    worst = std::max(worst, ns);
    if (ns > 500'000) ++over_500us;
  }
};

constexpr std::array<const char*, static_cast<std::size_t>(Stat::kCount)> kStatNames{
    "display tick interval", "main timer lateness", "main loop wait overshoot", "main queue post-to-run"};

struct Blame {
  std::uint64_t count = 0;
  double late_ns = 0;
};

struct Item {
  const char* name = nullptr;
  std::uint64_t start_ns = 0, end_ns = 0;
};

struct Report {
  std::array<Spread, static_cast<std::size_t>(Stat::kCount)> spreads{};
  std::map<std::string, Peak> main_items;
  std::map<std::string, Blame> blame;
  std::mutex lock;
  std::uint64_t window_start_ns = 0;
  Sums all, late;
  double worst_overshoot = 0;
  pid_t thread = 0;
  std::uint64_t other_threads = 0;
  Peak fence, handlers, wake, present, tick_late;
  std::uint64_t ticks_early = 0, ticks_over_500us = 0;
};

Report& Shared() {
  static Report* report = new Report;
  return *report;
}

std::uint64_t LateNs() {
  static const std::uint64_t late = [] {
    const char* value = std::getenv("NIGHTCAP_PACING_LATE_MS");
    const double ms = value != nullptr ? std::strtod(value, nullptr) : 0.0;
    return static_cast<std::uint64_t>((ms > 0 ? ms : kDefaultLateMs) * 1e6);
  }();
  return late;
}

bool PrintLateFrames() {
  static const bool print = [] {
    const char* value = std::getenv("NIGHTCAP_PACING");
    return value != nullptr && std::string_view(value) == "frames";
  }();
  return print;
}

std::uint64_t SlowCallNs() {
  static const std::uint64_t slow = [] {
    const char* value = std::getenv("NIGHTCAP_PACING_SLOW_CALL_MS");
    const double ms = value != nullptr ? std::strtod(value, nullptr) : 0.0;
    return static_cast<std::uint64_t>((ms > 0 ? ms : 1.0) * 1e6);
  }();
  return slow;
}

// UTC wall time, so a line matches the client's own log.
std::array<char, 32> UtcNow() {
  timespec utc{};
  clock_gettime(CLOCK_REALTIME, &utc);
  tm parts{};
  gmtime_r(&utc.tv_sec, &parts);
  std::array<char, 32> text{};
  std::snprintf(text.data(), text.size(), "%02d:%02d:%02d.%03ldZ", parts.tm_hour, parts.tm_min, parts.tm_sec,
                utc.tv_nsec / 1'000'000);
  return text;
}

std::array<char, 16> ThreadName() {
  std::array<char, 16> name{};
  if (pthread_getname_np(pthread_self(), name.data(), name.size()) != 0) name[0] = '\0';
  return name;
}

// While a render-thread frame runs past kSampleAfterNs, a thread reads what
// it is blocked in from /proc: the syscall, the file behind its fd, and the
// kernel function it sleeps in, beside the named call it is inside.
constexpr std::uint64_t kSampleAfterNs = 2'000'000;
constexpr long kSampleEveryNs = 500'000;
constexpr std::size_t kMaxSamples = 256;

std::atomic<std::uint64_t> g_frame_start_ns{0};

struct StallSample {
  std::uint64_t at_ns = 0;
  const char* doing = nullptr;
  char state = '?';
  std::array<char, 112> where{};
};

struct Stalls {
  std::mutex lock;
  std::uint64_t frame_ns = 0;
  std::vector<StallSample> samples;
};

Stalls& SharedStalls() {
  static Stalls* stalls = new Stalls;
  return *stalls;
}

const char* SyscallName(long nr) {
  switch (nr) {
    case 0: return "read";
    case 1: return "write";
    case 3: return "close";
    case 5: return "fstat";
    case 7: return "poll";
    case 9: return "mmap";
    case 10: return "mprotect";
    case 11: return "munmap";
    case 16: return "ioctl";
    case 17: return "pread64";
    case 18: return "pwrite64";
    case 19: return "readv";
    case 20: return "writev";
    case 23: return "select";
    case 24: return "sched_yield";
    case 25: return "mremap";
    case 28: return "madvise";
    case 35: return "nanosleep";
    case 74: return "fsync";
    case 75: return "fdatasync";
    case 202: return "futex";
    case 230: return "clock_nanosleep";
    case 232: return "epoll_wait";
    case 257: return "openat";
    case 271: return "ppoll";
    case 281: return "epoll_pwait";
    case 441: return "epoll_pwait2";
    default: return nullptr;
  }
}

bool TakesFd(long nr) {
  switch (nr) {
    case 0: case 1: case 3: case 5: case 16: case 17: case 18: case 19: case 20: case 74: case 75:
      return true;
    default:
      return false;
  }
}

std::string_view ReadProc(int fd, char* buffer, std::size_t size) {
  const ssize_t got = pread(fd, buffer, size - 1, 0);
  if (got <= 0) return {};
  std::size_t n = static_cast<std::size_t>(got);
  while (n > 0 && (buffer[n - 1] == '\n' || buffer[n - 1] == ' ')) --n;
  return {buffer, n};
}

void DescribeBlock(int syscall_fd, int wchan_fd, int stat_fd, StallSample& s) {
  char text[256];
  const std::string_view stat = ReadProc(stat_fd, text, sizeof(text));
  if (const std::size_t close = stat.rfind(')'); close != std::string_view::npos && close + 2 < stat.size()) {
    s.state = stat[close + 2];
  }
  char wchan[64];
  std::string_view sleeping = ReadProc(wchan_fd, wchan, sizeof(wchan));
  if (sleeping == "0") sleeping = {};
  const std::string_view call = ReadProc(syscall_fd, text, sizeof(text));
  std::string what;
  if (call.starts_with("running")) {
    what = "running";
  } else {
    const long nr = std::strtol(std::string(call.substr(0, call.find(' '))).c_str(), nullptr, 10);
    if (nr < 0) {
      what = "no syscall";
    } else {
      const char* name = SyscallName(nr);
      what = name != nullptr ? name : "syscall " + std::to_string(nr);
      if (TakesFd(nr)) {
        const std::size_t arg = call.find("0x");
        const long fd = arg == std::string_view::npos ? -1 : std::strtol(call.data() + arg, nullptr, 16);
        char target[80] = "?";
        const std::string link = "/proc/self/fd/" + std::to_string(fd);
        const ssize_t len = readlink(link.c_str(), target, sizeof(target) - 1);
        if (len > 0) target[len] = '\0';
        what += "(" + std::string(target) + ")";
      }
    }
  }
  if (!sleeping.empty()) what += " in " + std::string(sleeping);
  std::snprintf(s.where.data(), s.where.size(), "%s", what.c_str());
}

void SampleStalls(pid_t tid) {
  pthread_setname_np(pthread_self(), "nightcap-stalls");
  const std::string task = "/proc/self/task/" + std::to_string(tid) + "/";
  const int syscall_fd = open((task + "syscall").c_str(), O_RDONLY | O_CLOEXEC);
  const int wchan_fd = open((task + "wchan").c_str(), O_RDONLY | O_CLOEXEC);
  const int stat_fd = open((task + "stat").c_str(), O_RDONLY | O_CLOEXEC);
  if (syscall_fd < 0 || wchan_fd < 0 || stat_fd < 0) {
    std::fprintf(stderr, "[pacing] stall sampler off: cannot read %s\n", task.c_str());
    return;
  }
  Stalls& stalls = SharedStalls();
  for (;;) {
    const timespec pause{0, kSampleEveryNs};
    clock_nanosleep(CLOCK_MONOTONIC, 0, &pause, nullptr);
    const std::uint64_t start = g_frame_start_ns.load(std::memory_order_acquire);
    const std::uint64_t now = Now();
    if (start == 0 || now < start + kSampleAfterNs) continue;
    StallSample s;
    s.at_ns = now - start;
    s.doing = g_render_doing.load(std::memory_order_relaxed);
    DescribeBlock(syscall_fd, wchan_fd, stat_fd, s);
    const std::lock_guard guard(stalls.lock);
    if (stalls.frame_ns != start) {
      stalls.frame_ns = start;
      stalls.samples.clear();
    }
    if (stalls.samples.size() < kMaxSamples) stalls.samples.push_back(s);
  }
}

// Prints the samples taken during the frame that began at frame_ns, runs of
// the same place folded into one line.
void PrintStalls(std::uint64_t frame_ns) {
  Stalls& stalls = SharedStalls();
  const std::lock_guard guard(stalls.lock);
  if (stalls.frame_ns != frame_ns) return;
  const std::vector<StallSample>& all = stalls.samples;
  for (std::size_t i = 0; i < all.size();) {
    std::size_t j = i + 1;
    while (j < all.size() && all[j].doing == all[i].doing && all[j].state == all[i].state &&
           std::strcmp(all[j].where.data(), all[i].where.data()) == 0) {
      ++j;
    }
    std::fprintf(stderr, "[pacing]   at %.1fms: in %s, state %c, %s x%zu\n", static_cast<double>(all[i].at_ns) / 1e6,
                 all[i].doing != nullptr ? all[i].doing : "client code", all[i].state, all[i].where.data(), j - i);
    i = j;
  }
  stalls.samples.clear();
}

std::uint64_t ThreadCpuNs() {
  timespec t{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return ToNs(t);
}

rusage Minus(const rusage& a, const rusage& b) {
  rusage d{};
  d.ru_nivcsw = a.ru_nivcsw - b.ru_nivcsw;
  d.ru_nvcsw = a.ru_nvcsw - b.ru_nvcsw;
  d.ru_minflt = a.ru_minflt - b.ru_minflt;
  d.ru_majflt = a.ru_majflt - b.ru_majflt;
  return d;
}

double Ms(double ns) { return ns / 1e6; }

void Print(Report& r, std::uint64_t now_ns) {
  const double seconds = static_cast<double>(now_ns - r.window_start_ns) / 1e9;
  const auto per = [](const Sums& s, double v) { return s.frames == 0 ? 0.0 : v / static_cast<double>(s.frames); };
  std::fprintf(stderr, "[pacing] %.0fs, render thread %d: %llu frames, %llu late (>%.1fms), %llu frames on other threads\n",
               seconds, static_cast<int>(r.thread), static_cast<unsigned long long>(r.all.frames),
               static_cast<unsigned long long>(r.late.frames), Ms(static_cast<double>(LateNs())),
               static_cast<unsigned long long>(r.other_threads));
  std::fprintf(stderr, "[pacing]   per frame              all frames | late frames\n");
  const auto row = [&](const char* name, double a, double l, const char* unit) {
    std::fprintf(stderr, "[pacing]   %-20s %8.3f%s | %8.3f%s\n", name, per(r.all, a), unit, per(r.late, l), unit);
  };
  row("wall", Ms(r.all.wall), Ms(r.late.wall), "ms");
  row("cpu", Ms(r.all.cpu), Ms(r.late.cpu), "ms");
  row("runnable/untracked", Ms(r.all.rest), Ms(r.late.rest), "ms");
  for (std::size_t i = 0; i < kWaitKinds; ++i) {
    if (r.all.counts[i] == 0 && r.late.counts[i] == 0) continue;
    std::fprintf(stderr, "[pacing]   %-20s %8.3fms x%5.1f | %8.3fms x%5.1f\n", kNames[i], per(r.all, Ms(r.all.waits[i])),
                 per(r.all, r.all.counts[i]), per(r.late, Ms(r.late.waits[i])), per(r.late, r.late.counts[i]));
  }
  row("preempted", r.all.involuntary, r.late.involuntary, "  ");
  row("blocked", r.all.voluntary, r.late.voluntary, "  ");
  row("minor faults", r.all.minor, r.late.minor, "  ");
  row("major faults", r.all.major, r.late.major, "  ");
  row("timed out waits", r.all.timed_out, r.late.timed_out, "  ");
  row("oversleep", Ms(r.all.overshoot), Ms(r.late.overshoot), "ms");
  std::fprintf(stderr, "[pacing]   worst oversleep %.2fms\n", Ms(r.worst_overshoot));
  std::fprintf(stderr, "[pacing] gpu: %llu submissions, submit->fence %.2fms avg %.2fms worst, callbacks %.0fus avg %.0fus worst\n",
               static_cast<unsigned long long>(r.fence.count), Ms(r.fence.Mean()), Ms(r.fence.worst), r.handlers.Mean() / 1e3,
               r.handlers.worst / 1e3);
  std::fprintf(stderr, "[pacing] present thread: %llu presents, queued->start %.0fus avg %.0fus worst, present %.0fus avg %.0fus worst\n",
               static_cast<unsigned long long>(r.present.count), r.wake.Mean() / 1e3, r.wake.worst / 1e3,
               r.present.Mean() / 1e3, r.present.worst / 1e3);
  r.all = {};
  r.late = {};
  r.worst_overshoot = 0;
  r.other_threads = 0;
  r.fence = {};
  r.handlers = {};
  r.wake = {};
  std::fprintf(stderr, "[pacing] display link: %llu ticks, late %.0fus avg %.0fus worst, %llu over 0.5ms, %llu early\n",
               static_cast<unsigned long long>(r.tick_late.count + r.ticks_early), r.tick_late.Mean() / 1e3,
               r.tick_late.worst / 1e3, static_cast<unsigned long long>(r.ticks_over_500us),
               static_cast<unsigned long long>(r.ticks_early));
  for (std::size_t i = 0; i < r.spreads.size(); ++i) {
    const Spread& s = r.spreads[i];
    if (s.count == 0) continue;
    const double n = static_cast<double>(s.count), mean = s.sum / n;
    std::fprintf(stderr, "[pacing] %s: %llu, mean %.0fus, stdev %.0fus, worst %.0fus, %llu over 0.5ms\n", kStatNames[i],
                 static_cast<unsigned long long>(s.count), mean / 1e3,
                 std::sqrt(std::max(0.0, s.squares / n - mean * mean)) / 1e3, s.worst / 1e3,
                 static_cast<unsigned long long>(s.over_500us));
  }
  const auto top = [](const auto& table, auto weight, std::size_t n) {
    std::vector<std::pair<double, std::string>> order;
    for (const auto& [name, v] : table) order.emplace_back(weight(v), name);
    std::sort(order.rbegin(), order.rend());
    if (order.size() > n) order.resize(n);
    return order;
  };
  for (const auto& [ns, name] : top(r.main_items, [](const Peak& p) { return p.sum; }, 10)) {
    const Peak& p = r.main_items[name];
    std::fprintf(stderr, "[pacing] main thread: %-34s %8.0fms total, %7llu runs, %6.0fus avg, %7.0fus worst\n", name.c_str(),
                 ns / 1e6, static_cast<unsigned long long>(p.count), p.Mean() / 1e3, p.worst / 1e3);
  }
  for (const auto& [ns, name] : top(r.blame, [](const Blame& b) { return b.late_ns; }, 8)) {
    const Blame& b = r.blame[name];
    std::fprintf(stderr, "[pacing] late timer (>0.5ms) while running %-30s %6llu times, %7.0fms late in total\n", name.c_str(),
                 static_cast<unsigned long long>(b.count), ns / 1e6);
  }
  r.main_items.clear();
  r.blame.clear();
  r.spreads = {};
  r.present = {};
  r.tick_late = {};
  r.ticks_early = r.ticks_over_500us = 0;
  r.window_start_ns = now_ns;
}

struct ThreadMark {
  std::uint64_t wall_ns = 0, cpu_ns = 0;
  rusage usage{};
};

thread_local ThreadMark t_mark;

}

void EndFrame() {
  const std::uint64_t now = Now();
  const std::uint64_t cpu = ThreadCpuNs();
  rusage usage{};
  getrusage(RUSAGE_THREAD, &usage);
  const ThreadWaits waits = t_waits;
  t_waits = {};
  const ThreadMark previous = t_mark;
  t_mark = {now, cpu, usage};
  if (previous.wall_ns == 0) return;
  const double wall = static_cast<double>(now - previous.wall_ns);
  const double used = static_cast<double>(cpu - previous.cpu_ns);
  double waited = 0;
  for (const std::uint64_t ns : waits.ns) waited += static_cast<double>(ns);
  const double rest = wall - used - waited;
  const rusage delta = Minus(usage, previous.usage);
  const bool late = now - previous.wall_ns > LateNs();

  Report& r = Shared();
  const std::lock_guard guard(r.lock);
  const pid_t self = gettid();
  if (r.thread == 0) {
    r.thread = self;
    t_render_thread = true;
    if (PrintLateFrames()) {
      std::fprintf(stderr, "[pacing] render thread %d, pid %d\n", static_cast<int>(self), static_cast<int>(getpid()));
      std::thread(SampleStalls, self).detach();
    }
  }
  if (r.thread != self) {
    ++r.other_threads;
    return;
  }
  g_frame_start_ns.store(now, std::memory_order_release);
  if (r.window_start_ns == 0) r.window_start_ns = now;
  r.all.Add(wall, used, rest, waits, delta);
  r.worst_overshoot = std::max(r.worst_overshoot, static_cast<double>(waits.worst_overshoot_ns));
  if (late) {
    r.late.Add(wall, used, rest, waits, delta);
    if (PrintLateFrames()) {
      std::fprintf(stderr,
                   "[pacing] late frame %s %.2fms: cpu %.2f, runnable/untracked %.2f, preempted %ld, blocked %ld, "
                   "faults %ld (major %ld)",
                   UtcNow().data(), Ms(wall), Ms(used), Ms(rest), delta.ru_nivcsw, delta.ru_nvcsw,
                   delta.ru_minflt + delta.ru_majflt, delta.ru_majflt);
      for (std::size_t i = 0; i < kWaitKinds; ++i) {
        if (waits.ns[i] >= 100'000) {
          std::fprintf(stderr, ", %s %.2f x%u", kNames[i], Ms(static_cast<double>(waits.ns[i])), waits.count[i]);
        }
      }
      std::fprintf(stderr, "\n");
      PrintStalls(previous.wall_ns);
    }
  }
  if (now - r.window_start_ns >= kWindowNs) Print(r, now);
}

void GpuDone(std::uint64_t submitted_ns, std::uint64_t fence_ns, std::uint64_t handlers_ns) {
  Report& r = Shared();
  const std::lock_guard guard(r.lock);
  r.fence.Add(static_cast<double>(fence_ns - submitted_ns));
  r.handlers.Add(static_cast<double>(handlers_ns - fence_ns));
}

thread_local std::array<Item, 64> t_items{};
thread_local std::size_t t_next_item = 0;

void MainItem(const char* name, std::uint64_t start_ns, std::uint64_t end_ns) {
  t_items[t_next_item++ % t_items.size()] = {name, start_ns, end_ns};
  if (PrintLateFrames() && end_ns - start_ns > SlowCallNs()) {
    std::fprintf(stderr, "[pacing] slow main item %s %s: %.2fms\n", UtcNow().data(), name,
                 Ms(static_cast<double>(end_ns - start_ns)));
  }
  Report& r = Shared();
  const std::lock_guard guard(r.lock);
  r.main_items[name].Add(static_cast<double>(end_ns - start_ns));
}

void LateTimer(std::uint64_t due_ns, std::uint64_t now_ns) {
  if (now_ns < due_ns + 500'000) return;
  const char* culprit = "nothing tracked";
  std::uint64_t best_start = 0;
  for (const Item& item : t_items) {
    if (item.name != nullptr && item.start_ns <= due_ns && due_ns < item.end_ns && item.start_ns >= best_start) {
      culprit = item.name;
      best_start = item.start_ns;
    }
  }
  Report& r = Shared();
  const std::lock_guard guard(r.lock);
  Blame& b = r.blame[culprit];
  ++b.count;
  b.late_ns += static_cast<double>(now_ns - due_ns);
}

void Sample(Stat stat, std::int64_t ns) {
  Report& r = Shared();
  const std::lock_guard guard(r.lock);
  r.spreads[static_cast<std::size_t>(stat)].Add(static_cast<double>(std::max<std::int64_t>(ns, 0)));
}

void DisplayTick(std::int64_t late_ns) {
  Report& r = Shared();
  const std::lock_guard guard(r.lock);
  if (late_ns < 0) {
    ++r.ticks_early;
    return;
  }
  r.tick_late.Add(static_cast<double>(late_ns));
  if (late_ns > 500'000) ++r.ticks_over_500us;
}

// Free unless NIGHTCAP_PACING=frames: the thread CPU clock is a syscall,
// and these run several times a frame.
Call::Call(const char* name, Wait kind) : name_(name), kind_(kind), start_ns_(0), cpu_ns_(0) {
  if (!PrintLateFrames()) return;
  start_ns_ = Now();
  cpu_ns_ = ThreadCpuNs();
  if (t_render_thread) previous_ = g_render_doing.exchange(name, std::memory_order_relaxed);
}

Call::~Call() {
  if (start_ns_ == 0) return;
  const std::uint64_t wall = Now() - start_ns_;
  const std::uint64_t cpu = ThreadCpuNs() - cpu_ns_;
  if (t_render_thread) g_render_doing.store(previous_, std::memory_order_relaxed);
  if (kind_ != Wait::kCount) {
    const auto i = static_cast<std::size_t>(kind_);
    t_waits.ns[i] += wall > cpu ? wall - cpu : 0;
    ++t_waits.count[i];
  }
  if (PrintLateFrames() && wall > SlowCallNs()) {
    std::fprintf(stderr, "[pacing] slow call %s %s: %.2fms, cpu %.2fms, on %s\n", UtcNow().data(), name_,
                 Ms(static_cast<double>(wall)), Ms(static_cast<double>(cpu)), ThreadName().data());
  }
}

void Presented(std::uint64_t queued_ns, std::uint64_t started_ns, std::uint64_t finished_ns) {
  Report& r = Shared();
  const std::lock_guard guard(r.lock);
  r.wake.Add(static_cast<double>(started_ns - queued_ns));
  r.present.Add(static_cast<double>(finished_ns - started_ns));
}

}
