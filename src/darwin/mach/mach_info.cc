// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// task_info, thread_info, host_statistics and host_processor_info, from
// /proc and getrusage. Counts are in natural_t words; a flavor that has grown
// fills the largest revision that fits the caller's count, as xnu does.

#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "generated/abi.h"
#include "libsystem/images.h"
#include "mach.h"
#include "registry.h"
#include "nightcap/darwin/core_pinning.h"

namespace nightcap::darwin::mach {
namespace {

std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// The number after "key:" or "key " at the start of a line, 0 if absent.
std::uint64_t field(std::string_view text, std::string_view key) {
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, end - at);
        at = end + 1;
        if (line.size() <= key.size() || !line.starts_with(key)) continue;
        if (line[key.size()] != ':' && line[key.size()] != ' ') continue;
        const char* p = line.data() + key.size() + 1;
        const char* last = line.data() + line.size();
        while (p < last && (*p == ' ' || *p == '\t')) ++p;
        std::uint64_t value = 0;
        std::from_chars(p, last, value);
        return value;
    }
    return 0;
}

std::uint32_t narrow(std::uint64_t value) {
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(value, std::numeric_limits<std::uint32_t>::max()));
}

template <typename T>
Return reply(const T& value, std::initializer_list<int> revisions, void* out, std::uint32_t* count, Return too_small) {
    if (out == nullptr || count == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    std::uint32_t fit = 0;
    for (const int words : revisions) {
        const auto size = static_cast<std::uint32_t>(words);
        if (size <= *count) fit = std::max(fit, size);
    }
    if (fit == 0) return too_small;
    std::memcpy(out, &value, std::min<std::size_t>(sizeof value, std::size_t{fit} * sizeof(std::uint32_t)));
    *count = fit;
    return abi::DARWIN_KERN_SUCCESS;
}

abi::time_value to_time(const timeval& t) {
    return {static_cast<std::int32_t>(t.tv_sec), static_cast<std::int32_t>(t.tv_usec)};
}

std::uint64_t page() { return static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE)); }

struct TaskMemory {
    std::uint64_t virtual_size, resident, peak, anon, file, shmem, swap;
};

TaskMemory task_memory() {
    const std::string status = read_file("/proc/self/status");
    const auto bytes = [&](std::string_view key) { return field(status, key) * 1024; };
    const std::uint64_t resident = bytes("VmRSS");
    // Linux updates VmHWM lazily, so it can trail VmRSS.
    return {bytes("VmSize"),   resident,       std::max(bytes("VmHWM"), resident), bytes("RssAnon"), bytes("RssFile"),
            bytes("RssShmem"), bytes("VmSwap")};
}

Return darwin_task_info(Name task, int flavor, void* out, std::uint32_t* count) {
    // The one flavor a crash handler asks about another task.
    if (flavor == abi::DARWIN_TASK_DYLD_INFO) {
        const std::optional<pid_t> pid = task_pid(task);
        if (!pid) return abi::DARWIN_KERN_INVALID_ARGUMENT;
        const std::optional<DyldInfo> dyld = dyld_info(*pid);
        if (!dyld) return abi::DARWIN_KERN_FAILURE;
        const abi::task_dyld_info info{dyld->address, dyld->size, abi::DARWIN_TASK_DYLD_ALL_IMAGE_INFO_64};
        return reply(info, {abi::DARWIN_TASK_DYLD_INFO_COUNT}, out, count, abi::DARWIN_KERN_INVALID_ARGUMENT);
    }
    if (task != kTaskPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    rusage usage{};
    switch (flavor) {
    // Darwin's basic info times are those of exited threads; TASK_THREAD_TIMES_INFO
    // has the live ones. All the time is counted there, so the two still add up.
    case abi::DARWIN_TASK_BASIC_INFO_64: {
        const TaskMemory memory = task_memory();
        abi::task_basic_info_64 info{};
        info.virtual_size = memory.virtual_size;
        info.resident_size = memory.resident;
        info.policy = abi::DARWIN_POLICY_TIMESHARE;
        return reply(info, {abi::DARWIN_TASK_BASIC_INFO_64_COUNT}, out, count, abi::DARWIN_KERN_INVALID_ARGUMENT);
    }
    case abi::DARWIN_MACH_TASK_BASIC_INFO: {
        const TaskMemory memory = task_memory();
        abi::mach_task_basic_info info{};
        info.virtual_size = memory.virtual_size;
        info.resident_size = memory.resident;
        info.resident_size_max = memory.peak;
        info.policy = abi::DARWIN_POLICY_TIMESHARE;
        return reply(info, {abi::DARWIN_MACH_TASK_BASIC_INFO_COUNT}, out, count, abi::DARWIN_KERN_INVALID_ARGUMENT);
    }
    case abi::DARWIN_TASK_THREAD_TIMES_INFO: {
        getrusage(RUSAGE_SELF, &usage);
        const abi::task_thread_times_info info{to_time(usage.ru_utime), to_time(usage.ru_stime)};
        return reply(info, {abi::DARWIN_TASK_THREAD_TIMES_INFO_COUNT}, out, count, abi::DARWIN_KERN_INVALID_ARGUMENT);
    }
    // phys_footprint is what the task costs the machine: anonymous and shared
    // memory, resident or swapped. Mac's compressed memory is the host's swap.
    case abi::DARWIN_TASK_VM_INFO: {
        const TaskMemory memory = task_memory();
        abi::task_vm_info info{};
        info.virtual_size = memory.virtual_size;
        info.page_size = static_cast<std::int32_t>(page());
        info.resident_size = memory.resident;
        info.resident_size_peak = memory.peak;
        info.internal = memory.anon + memory.shmem;
        info.external = memory.file;
        info.compressed = memory.swap;
        info.phys_footprint = memory.anon + memory.shmem + memory.swap;
        return reply(info,
                     {abi::DARWIN_TASK_VM_INFO_REV0_COUNT, abi::DARWIN_TASK_VM_INFO_REV1_COUNT,
                      abi::DARWIN_TASK_VM_INFO_REV2_COUNT, abi::DARWIN_TASK_VM_INFO_REV3_COUNT,
                      abi::DARWIN_TASK_VM_INFO_REV4_COUNT, abi::DARWIN_TASK_VM_INFO_REV5_COUNT,
                      abi::DARWIN_TASK_VM_INFO_REV6_COUNT, abi::DARWIN_TASK_VM_INFO_COUNT},
                     out, count, abi::DARWIN_KERN_INVALID_ARGUMENT);
    }
    default: return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
}

struct ThreadStat {
    char state = 'R';
    timeval user{}, system{};
    std::string name;
};

timeval from_ticks(unsigned long long ticks) {
    const auto hz = static_cast<unsigned long long>(std::max(1L, sysconf(_SC_CLK_TCK)));
    return {static_cast<time_t>(ticks / hz), static_cast<suseconds_t>(ticks % hz * 1'000'000 / hz)};
}

// A crash handler asks about another process's threads; those ports were checked against the thread's start time.
// Only THREAD_EXTENDED_INFO asks for the name, so the other flavors skip reading it.
std::optional<ThreadStat> read_thread(pid_t tid, bool foreign, bool named) {
    const std::string dir = (foreign ? "/proc/" : "/proc/self/task/") + std::to_string(tid);
    ThreadStat out;
    if (named) {
        out.name = read_file(dir + "/comm");
        if (!out.name.empty() && out.name.back() == '\n') out.name.pop_back();
    }
    if (tid == gettid()) {
        rusage usage{};
        getrusage(RUSAGE_THREAD, &usage);
        out.user = usage.ru_utime;
        out.system = usage.ru_stime;
        return out;
    }
    const std::string stat = read_file(dir + "/stat");
    const std::size_t close = stat.rfind(')');
    if (close == std::string::npos) return std::nullopt;
    std::istringstream fields(stat.substr(close + 2));
    unsigned long long skip = 0, user = 0, system = 0;
    fields >> out.state;
    for (int i = 0; i < 10; ++i) fields >> skip;  // ppid through cmajflt
    fields >> user >> system;
    if (!fields) return std::nullopt;
    out.user = from_ticks(user);
    out.system = from_ticks(system);
    return out;
}

int run_state(char state) {
    switch (state) {
    case 'R': return abi::DARWIN_TH_STATE_RUNNING;
    case 'D': return abi::DARWIN_TH_STATE_UNINTERRUPTIBLE;
    case 'T':
    case 't': return abi::DARWIN_TH_STATE_STOPPED;
    case 'Z':
    case 'X': return abi::DARWIN_TH_STATE_HALTED;
    default: return abi::DARWIN_TH_STATE_WAITING;
    }
}

Return darwin_thread_info(Name thread, int flavor, void* out, std::uint32_t* count) {
    const std::optional<Port> port = find_port(thread);
    if (!port || port->kind != Kind::kThread) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    const pid_t tid = port->value;
    const std::optional<ThreadStat> stat =
        read_thread(tid, port->start != 0, flavor == abi::DARWIN_THREAD_EXTENDED_INFO);
    if (!stat) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    switch (flavor) {
    case abi::DARWIN_THREAD_BASIC_INFO: {
        abi::thread_basic_info info{};
        info.user_time = to_time(stat->user);
        info.system_time = to_time(stat->system);
        info.policy = abi::DARWIN_POLICY_TIMESHARE;
        info.run_state = run_state(stat->state);
        return reply(info, {abi::DARWIN_THREAD_BASIC_INFO_COUNT}, out, count, abi::DARWIN_KERN_INVALID_ARGUMENT);
    }
    // thread_id matches pthread_threadid_np; the handle is known only for the caller.
    case abi::DARWIN_THREAD_IDENTIFIER_INFO: {
        abi::thread_identifier_info info{};
        info.thread_id = static_cast<std::uint64_t>(tid);
        if (tid == gettid()) info.thread_handle = static_cast<std::uint64_t>(pthread_self());
        return reply(info, {abi::DARWIN_THREAD_IDENTIFIER_INFO_COUNT}, out, count, abi::DARWIN_KERN_INVALID_ARGUMENT);
    }
    // Times in nanoseconds; 31 is Darwin's default timeshare priority.
    case abi::DARWIN_THREAD_EXTENDED_INFO: {
        const auto nanos = [](const timeval& t) {
            return static_cast<std::uint64_t>(t.tv_sec) * 1'000'000'000 + static_cast<std::uint64_t>(t.tv_usec) * 1'000;
        };
        abi::thread_extended_info info{};
        info.pth_user_time = nanos(stat->user);
        info.pth_system_time = nanos(stat->system);
        info.pth_policy = abi::DARWIN_POLICY_TIMESHARE;
        info.pth_run_state = run_state(stat->state);
        info.pth_curpri = 31;
        info.pth_priority = 31;
        info.pth_maxpriority = 63;
        stat->name.copy(info.pth_name, sizeof info.pth_name - 1);
        return reply(info, {abi::DARWIN_THREAD_EXTENDED_INFO_COUNT}, out, count, abi::DARWIN_KERN_INVALID_ARGUMENT);
    }
    default: return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
}

// Page counts from /proc/meminfo and event counts from /proc/vmstat.
abi::vm_statistics64 vm_statistics() {
    const std::string meminfo = read_file("/proc/meminfo");
    const std::string vmstat = read_file("/proc/vmstat");
    const std::uint64_t kb_per_page = std::max<std::uint64_t>(page() / 1024, 1);
    const auto pages = [&](std::string_view key) { return field(meminfo, key) / kb_per_page; };
    abi::vm_statistics64 out{};
    out.free_count = narrow(pages("MemFree"));
    out.active_count = narrow(pages("Active"));
    out.inactive_count = narrow(pages("Inactive"));
    out.wire_count = narrow(pages("Unevictable") + pages("KernelStack") + pages("PageTables") + pages("SUnreclaim"));
    out.reactivations = field(vmstat, "pgactivate");
    out.pageins = field(vmstat, "pgmajfault");
    out.pageouts = field(vmstat, "pswpout");
    out.faults = field(vmstat, "pgfault");
    out.swapins = field(vmstat, "pswpin");
    out.swapouts = field(vmstat, "pswpout");
    out.compressor_page_count = narrow(pages("Zswap"));
    out.internal_page_count = narrow(pages("AnonPages"));
    out.external_page_count = narrow(pages("Active(file)") + pages("Inactive(file)"));
    out.swapped_count = pages("SwapTotal") - std::min(pages("SwapTotal"), pages("SwapFree"));
    return out;
}

struct Ticks {
    std::uint32_t state[4] = {};
};

// The "cpu" line of /proc/stat, or "cpu<n>" for one processor. Darwin's
// system time includes interrupts and its idle time I/O waits.
std::optional<Ticks> parse_ticks(std::string_view line) {
    std::istringstream fields{std::string(line.substr(line.find(' ')))};
    unsigned long long user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0;
    fields >> user >> nice >> system >> idle >> iowait >> irq >> softirq;
    if (!fields) return std::nullopt;
    Ticks out;
    out.state[abi::DARWIN_CPU_STATE_USER] = static_cast<std::uint32_t>(user);
    out.state[abi::DARWIN_CPU_STATE_SYSTEM] = static_cast<std::uint32_t>(system + irq + softirq);
    out.state[abi::DARWIN_CPU_STATE_IDLE] = static_cast<std::uint32_t>(idle + iowait);
    out.state[abi::DARWIN_CPU_STATE_NICE] = static_cast<std::uint32_t>(nice);
    return out;
}

// Index 0 is the whole machine, n + 1 processor n.
std::vector<Ticks> cpu_ticks(std::size_t processors) {
    std::vector<Ticks> out(processors + 1);
    std::istringstream stat(read_file("/proc/stat"));
    for (std::string line; std::getline(stat, line) && line.starts_with("cpu");) {
        std::size_t slot = 0;
        if (line[3] != ' ') {
            std::size_t cpu = 0;
            const auto [end, error] = std::from_chars(line.data() + 3, line.data() + line.size(), cpu);
            if (error != std::errc{} || cpu >= processors) continue;
            slot = cpu + 1;
        }
        if (auto ticks = parse_ticks(line)) out[slot] = *ticks;
    }
    return out;
}

Return darwin_host_statistics(Name host, int flavor, void* out, std::uint32_t* count) {
    if (host != kHostPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    switch (flavor) {
    case abi::DARWIN_HOST_VM_INFO: {
        const abi::vm_statistics64 full = vm_statistics();
        abi::vm_statistics info{};
        info.free_count = full.free_count;
        info.active_count = full.active_count;
        info.inactive_count = full.inactive_count;
        info.wire_count = full.wire_count;
        info.reactivations = narrow(full.reactivations);
        info.pageins = narrow(full.pageins);
        info.pageouts = narrow(full.pageouts);
        info.faults = narrow(full.faults);
        return reply(info,
                     {abi::DARWIN_HOST_VM_INFO_REV0_COUNT, abi::DARWIN_HOST_VM_INFO_REV1_COUNT,
                      abi::DARWIN_HOST_VM_INFO_REV2_COUNT},
                     out, count, abi::DARWIN_KERN_FAILURE);
    }
    case abi::DARWIN_HOST_CPU_LOAD_INFO: {
        abi::host_cpu_load_info info{};
        std::memcpy(info.cpu_ticks, cpu_ticks(0).front().state, sizeof info.cpu_ticks);
        return reply(info, {abi::DARWIN_HOST_CPU_LOAD_INFO_COUNT}, out, count, abi::DARWIN_KERN_FAILURE);
    }
    default: return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
}

Return darwin_host_statistics64(Name host, int flavor, void* out, std::uint32_t* count) {
    if (host != kHostPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (flavor != abi::DARWIN_HOST_VM_INFO64) return darwin_host_statistics(host, flavor, out, count);
    return reply(vm_statistics(),
                 {abi::DARWIN_HOST_VM_INFO64_REV0_COUNT, abi::DARWIN_HOST_VM_INFO64_REV1_COUNT,
                  abi::DARWIN_HOST_VM_INFO64_REV2_COUNT, abi::DARWIN_HOST_VM_INFO64_COUNT},
                 out, count, abi::DARWIN_KERN_FAILURE);
}

// The array is the caller's to vm_deallocate.
Return darwin_host_processor_info(Name host, int flavor, std::uint32_t* processors, abi::processor_cpu_load_info** info,
                                  std::uint32_t* info_count) {
    if (host != kHostPort || flavor != abi::DARWIN_PROCESSOR_CPU_LOAD_INFO) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (processors == nullptr || info == nullptr || info_count == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    const auto configured = static_cast<std::size_t>(std::max(1L, sysconf(_SC_NPROCESSORS_CONF)));
    const std::vector<Ticks> ticks = cpu_ticks(configured);
    // With performance.cpu_cores, one row per CPU the game may run on.
    std::vector<std::size_t> ids;
    const auto told = static_cast<std::size_t>(ReportedCpus(static_cast<int>(configured)));
    cpu_set_t allowed;
    CPU_ZERO(&allowed);
    if (told < configured && sched_getaffinity(0, sizeof allowed, &allowed) == 0) {
        for (std::size_t cpu = 0; cpu < configured && ids.size() < told; ++cpu) {
            if (CPU_ISSET(cpu, &allowed)) ids.push_back(cpu);
        }
    }
    if (ids.empty()) {
        for (std::size_t cpu = 0; cpu < told; ++cpu) ids.push_back(cpu);
    }
    const std::size_t cpus = ids.size();
    std::uintptr_t address = 0;
    if (const Return error = allocate_pages(&address, cpus * sizeof(abi::processor_cpu_load_info), true); error != 0) {
        return abi::DARWIN_KERN_RESOURCE_SHORTAGE;
    }
    auto* rows = reinterpret_cast<abi::processor_cpu_load_info*>(address);
    for (std::size_t i = 0; i < cpus; ++i)
        std::memcpy(rows[i].cpu_ticks, ticks[ids[i] + 1].state, sizeof rows[i].cpu_ticks);
    *processors = static_cast<std::uint32_t>(cpus);
    *info = rows;
    *info_count = static_cast<std::uint32_t>(cpus) * abi::DARWIN_PROCESSOR_CPU_LOAD_INFO_COUNT;
    return abi::DARWIN_KERN_SUCCESS;
}

}
}

namespace nightcap::darwin {

void register_mach_info(loader::HostLibrary& library) {
    using namespace mach;
    define(library, "_task_info", &darwin_task_info);
    define(library, "_thread_info", &darwin_thread_info);
    define(library, "_host_statistics", &darwin_host_statistics);
    define(library, "_host_statistics64", &darwin_host_statistics64);
    define(library, "_host_processor_info", &darwin_host_processor_info);
}

}  // namespace nightcap::darwin
