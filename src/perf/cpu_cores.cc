// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/cpu_cores.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>

#include "nightcap/perf/game_mode.h"

namespace nightcap::perf {
namespace {

std::optional<std::int64_t> ReadNumber(const std::string& path) {
    std::ifstream file(path);
    std::string text;
    if (!std::getline(file, text)) return std::nullopt;
    std::int64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{}) return std::nullopt;
    return value;
}

bool Has(const cpu_set_t& set, int id) { return CPU_ISSET(static_cast<std::size_t>(id), &set); }
void Add(cpu_set_t& set, int id) { CPU_SET(static_cast<std::size_t>(id), &set); }

}  // namespace

cpu_set_t PickCpus(const cpu_set_t& allowed, std::span<const HostCpu> cpus, int count) {
    std::vector<HostCpu> order;
    for (int id = 0; id < CPU_SETSIZE; ++id) {
        if (!Has(allowed, id)) continue;
        const auto known = std::ranges::find(cpus, id, &HostCpu::id);
        // Unknown speed sorts last; an unknown core counts as a second thread.
        order.push_back(known != cpus.end() ? *known : HostCpu{.id = id, .max_khz = -1, .sibling = 1});
    }
    std::ranges::stable_sort(order, [](const HostCpu& a, const HostCpu& b) {
        return std::tuple(a.sibling, -a.max_khz, a.id) < std::tuple(b.sibling, -b.max_khz, b.id);
    });
    cpu_set_t picked;
    CPU_ZERO(&picked);
    const auto take = std::min<std::size_t>(order.size(), static_cast<std::size_t>(std::max(count, 0)));
    for (std::size_t i = 0; i < take; ++i) Add(picked, order[i].id);
    return picked;
}

std::vector<HostCpu> ReadHostCpus(const cpu_set_t& allowed) {
    std::vector<HostCpu> cpus;
    std::map<std::pair<std::int64_t, std::int64_t>, int> threads_seen;
    for (int id = 0; id < CPU_SETSIZE; ++id) {
        if (!Has(allowed, id)) continue;
        const std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(id) + "/";
        HostCpu cpu{.id = id, .max_khz = ReadNumber(base + "cpufreq/cpuinfo_max_freq").value_or(0)};
        const auto package = ReadNumber(base + "topology/physical_package_id");
        const auto core = ReadNumber(base + "topology/core_id");
        if (package && core) cpu.sibling = threads_seen[{*package, *core}]++;
        cpus.push_back(cpu);
    }
    return cpus;
}

Result<CpuLimit> LimitProcessCpus(int count) {
    const CpuAffinity affinity = host_cpu_affinity();
    cpu_set_t current;
    if (!affinity.read(current)) return fail("cannot read the process's CPU set");
    return LimitProcessCpus(count, affinity, ReadHostCpus(current));
}

void WithThreadCpus(const cpu_set_t& set, const std::function<void()>& start) {
    cpu_set_t own;
    const bool moved = sched_getaffinity(0, sizeof own, &own) == 0 && sched_setaffinity(0, sizeof set, &set) == 0;
    start();
    if (moved) sched_setaffinity(0, sizeof own, &own);
}

Result<CpuLimit> LimitProcessCpus(int count, const CpuAffinity& affinity, std::span<const HostCpu> cpus) {
    cpu_set_t current;
    if (!affinity.read(current)) return fail("cannot read the process's CPU set");
    CpuLimit limit;
    limit.of = CPU_COUNT(&current);
    limit.from = current;
    limit.kept = PickCpus(current, cpus, count);
    limit.count = CPU_COUNT(&limit.kept);
    if (limit.count == 0) return fail("no CPU to keep");
    if (limit.count < limit.of && !affinity.apply_to_all_threads(limit.kept)) {
        // Threads already moved go back, so the client isn't limited without being told.
        (void)affinity.apply_to_all_threads(current);
        return fail("cannot move every thread onto " + CpuListText(limit.kept));
    }
    return limit;
}

std::string CpuListText(const cpu_set_t& set) {
    std::string text;
    for (int id = 0; id < CPU_SETSIZE; ++id) {
        if (!Has(set, id)) continue;
        int last = id;
        while (last + 1 < CPU_SETSIZE && Has(set, last + 1)) ++last;
        if (!text.empty()) text += ',';
        text += std::to_string(id);
        if (last > id) text += '-' + std::to_string(last);
        id = last;
    }
    return text;
}

}  // namespace nightcap::perf
