// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/core_pinning.h"

#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

namespace nightcap::darwin {
namespace {

constexpr unsigned kQosUserInteractive = 0x21;
constexpr unsigned kQosUserInitiated = 0x19;
constexpr unsigned kQosBackground = 0x09;

struct CoreMasks {
    bool hybrid = false;
    cpu_set_t performance{};
    cpu_set_t efficiency{};
};

std::optional<cpu_set_t> read_cpu_list(const char* path) {
    std::ifstream file(path);
    std::string list;
    if (!std::getline(file, list)) return std::nullopt;
    return ParseCpuList(list);
}

const CoreMasks& core_masks() {
    static const CoreMasks masks = [] {
        CoreMasks out;
        const auto performance = read_cpu_list("/sys/devices/cpu_core/cpus");
        const auto efficiency = read_cpu_list("/sys/devices/cpu_atom/cpus");
        if (!performance || !efficiency) return out;
        out.performance = *performance;
        out.efficiency = *efficiency;
        out.hybrid = true;
        return out;
    }();
    return masks;
}

struct Pin {
    bool narrowed = false;
    cpu_set_t base{};
};

thread_local Pin t_pin;
std::mutex g_main_lock;
Pin g_main_pin;
std::atomic<int> g_reported_limit{0};

bool is_main() { return gettid() == getpid(); }

const cpu_set_t* class_cores(unsigned qos) {
    if (qos == kQosUserInteractive || qos == kQosUserInitiated) return &core_masks().performance;
    if (qos == kQosBackground) return &core_masks().efficiency;
    return nullptr;
}

const char* class_place(unsigned qos) {
    if (qos == kQosUserInteractive || qos == kQosUserInitiated) return "performance cores";
    if (qos == kQosBackground) return "efficiency cores";
    return "any core";
}

const char* narrow(pid_t tid, Pin& pin, unsigned qos) {
    const cpu_set_t* cores = class_cores(qos);
    if (cores == nullptr) {
        if (pin.narrowed) sched_setaffinity(tid, sizeof pin.base, &pin.base);
        pin.narrowed = false;
        return "any core";
    }
    cpu_set_t base;
    if (pin.narrowed) {
        base = pin.base;
    } else if (sched_getaffinity(tid, sizeof base, &base) != 0) {
        return "unchanged";
    }
    cpu_set_t want;
    CPU_AND(&want, &base, cores);
    if (CPU_COUNT(&want) == 0) return "unchanged, none of its cores are allowed";
    if (sched_setaffinity(tid, sizeof want, &want) != 0) return "unchanged";
    pin.base = base;
    pin.narrowed = true;
    return class_place(qos);
}

}

std::optional<cpu_set_t> ParseCpuList(std::string_view list) {
    cpu_set_t set;
    CPU_ZERO(&set);
    bool any = false;
    while (!list.empty()) {
        const std::size_t comma = list.find(',');
        std::string_view part = list.substr(0, comma);
        list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
        while (!part.empty() && (part.back() == '\n' || part.back() == ' ')) part.remove_suffix(1);
        if (part.empty()) continue;
        const std::size_t dash = part.find('-');
        int first = 0;
        int last = 0;
        const std::string_view low = part.substr(0, dash);
        const auto low_end = low.data() + low.size();
        if (auto [at, ec] = std::from_chars(low.data(), low_end, first); ec != std::errc{} || at != low_end) {
            return std::nullopt;
        }
        last = first;
        if (dash != std::string_view::npos) {
            const std::string_view high = part.substr(dash + 1);
            const auto high_end = high.data() + high.size();
            if (auto [at, ec] = std::from_chars(high.data(), high_end, last); ec != std::errc{} || at != high_end) {
                return std::nullopt;
            }
        }
        if (first < 0 || last < first || last >= CPU_SETSIZE) return std::nullopt;
        for (auto cpu = static_cast<std::size_t>(first); cpu <= static_cast<std::size_t>(last); ++cpu)
            CPU_SET(cpu, &set);
        any = true;
    }
    if (!any) return std::nullopt;
    return set;
}

bool CorePinningEnabled() {
    static const bool enabled = [] {
        const char* pin = std::getenv("NIGHTCAP_PIN_MAIN");
        if (pin != nullptr && std::string_view(pin) == "0") return false;
        return core_masks().hybrid;
    }();
    return enabled;
}

void KeepMainThreadOnPerformanceCoresAfter(std::chrono::seconds delay) {
    if (!CorePinningEnabled()) return;
    const pid_t main_thread = getpid();
    std::thread([main_thread, delay] {
        pthread_setname_np(pthread_self(), "nc-core-pin");
        std::this_thread::sleep_for(delay);
        const std::lock_guard guard(g_main_lock);
        if (g_main_pin.narrowed) return;
        const char* where = narrow(main_thread, g_main_pin, kQosUserInteractive);
        std::fprintf(stderr, "[nightcap] client main thread: %s\n", where);
    }).detach();
}

const char* PinForQos(unsigned qos) {
    if (!CorePinningEnabled() || std::getenv("NIGHTCAP_QOS_CORES") != nullptr) return "any core";
    if (is_main()) {
        const std::lock_guard guard(g_main_lock);
        return narrow(0, g_main_pin, qos);
    }
    return narrow(0, t_pin, qos);
}

void SetReportedCpuLimit(int limit) { g_reported_limit.store(std::max(limit, 0), std::memory_order_relaxed); }

int ReportedCpus(int host) {
    const int limit = g_reported_limit.load(std::memory_order_relaxed);
    return limit > 0 ? std::min(host, limit) : host;
}

std::optional<cpu_set_t> UnpinnedAffinity() {
    if (is_main()) {
        const std::lock_guard guard(g_main_lock);
        if (g_main_pin.narrowed) return g_main_pin.base;
        return std::nullopt;
    }
    if (t_pin.narrowed) return t_pin.base;
    return std::nullopt;
}

}
