// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/darwin/memory_report.h"

#include <dlfcn.h>
#include <malloc.h>
#include <sys/mman.h>
#include <sys/prctl.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "objc/objc_runtime.h"

#if NIGHTCAP_HAVE_METAL
#include <vk_mem_alloc.h>

#include "graphics/metal.h"
#include "nightcap/metal/device.h"
#include "nightcap/metal/resources.h"
#endif

namespace nightcap::darwin {

bool client_heap(std::size_t* commit, std::size_t* peak_commit);

namespace {

constexpr double kMiB = 1024.0 * 1024.0;

std::string ProcStatus() {
    std::ifstream status("/proc/self/status");
    std::string line;
    std::string out;
    while (std::getline(status, line)) {
        for (const std::string_view key : {"VmRSS:", "RssAnon:", "RssFile:", "RssShmem:", "VmSwap:", "Threads:"}) {
            if (!line.starts_with(key)) continue;
            std::string value = line.substr(key.size());
            value.erase(0, value.find_first_not_of(" \t"));
            out += " " + std::string(key.substr(0, key.size() - 1)) + "=" + value;
            break;
        }
    }
    return out;
}

// Resident memory by mapping, shared ones marked: names what the heap and
// shared-memory totals are made of.
std::string Mappings() {
    std::ifstream smaps("/proc/self/smaps");
    std::unordered_map<std::string, std::uint64_t> rss_kb;
    std::string line;
    std::string* current = nullptr;
    std::string key;
    while (std::getline(smaps, line)) {
        if (line.empty()) continue;
        if (line.find('-') < line.find(' ')) {
            std::size_t at = 0;
            std::string perms;
            for (int field = 0; field < 5 && at != std::string::npos; ++field) {
                const std::size_t end = line.find(' ', at);
                if (field == 1) perms = line.substr(at, end - at);
                at = end == std::string::npos ? end : line.find_first_not_of(' ', end);
            }
            std::string name = at == std::string::npos ? "[anon]" : line.substr(at);
            if (const std::size_t deleted = name.find(" (deleted)"); deleted != std::string::npos) name.resize(deleted);
            if (name.starts_with('/') && !name.starts_with("/dev/") && !name.starts_with("/memfd:")) {
                name = std::filesystem::path(name).filename().string();
            }
            key = (perms.size() > 3 && perms[3] == 's' ? "shared:" : "") + name;
            current = &key;
            continue;
        }
        if (current != nullptr && line.starts_with("Rss:")) {
            rss_kb[*current] += std::strtoull(line.c_str() + 4, nullptr, 10);
        }
    }
    std::vector<std::pair<std::string, std::uint64_t>> sorted(rss_kb.begin(), rss_kb.end());
    std::ranges::sort(sorted, [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string out = " mappings:";
    for (std::size_t i = 0; i < sorted.size() && i < 20 && sorted[i].second >= 4096; ++i) {
        out += " " + sorted[i].first + "=" + std::to_string(sorted[i].second / 1024) + "MiB";
    }
    return out;
}

std::string GpuHeaps() {
#if NIGHTCAP_HAVE_METAL
    const fnd::Id device_id = mtl::made_shared_device();
    const std::shared_ptr<metal::Device> device = device_id != nullptr ? mtl::device_of(device_id) : nullptr;
    if (device == nullptr) return " gpu=none";
    VmaAllocator allocator = device->vulkan().allocator();
    const VkPhysicalDeviceMemoryProperties* properties = nullptr;
    vmaGetMemoryProperties(allocator, &properties);
    VmaBudget budgets[VK_MAX_MEMORY_HEAPS]{};
    vmaGetHeapBudgets(allocator, budgets);
    char text[128];
    std::string out;
    std::snprintf(text, sizeof(text), " buffers=%lld textures=%lld metal_bytes=%.0fMiB",
                  static_cast<long long>(metal::LiveBuffers()), static_cast<long long>(metal::LiveTextures()),
                  static_cast<double>(device->allocated_bytes()) / kMiB);
    out += text;
    for (std::uint32_t heap = 0; heap < properties->memoryHeapCount; ++heap) {
        const bool local = (properties->memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
        std::snprintf(text, sizeof(text), " heap%u%s=%.0f/%.0fMiB(blocks %.0f)", heap, local ? "dev" : "host",
                      static_cast<double>(budgets[heap].usage) / kMiB, static_cast<double>(budgets[heap].budget) / kMiB,
                      static_cast<double>(budgets[heap].statistics.blockBytes) / kMiB);
        out += text;
    }
    return out;
#else
    return " gpu=none";
#endif
}

std::string TopClasses() {
    auto live = objc::live_instances();
    std::int64_t total = 0;
    for (const auto& entry : live) total += entry.second;
    std::ranges::sort(live, [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string out = " objc_total=" + std::to_string(total);
    for (std::size_t i = 0; i < live.size() && i < 20; ++i) {
        out += " " + live[i].first + "=" + std::to_string(live[i].second);
    }
    auto pools = objc::pool_activity();
    std::ranges::sort(pools, [](const auto& a, const auto& b) { return a.pending > b.pending; });
    out += " pools:";
    for (std::size_t i = 0; i < pools.size() && i < 8; ++i) {
        const auto& p = pools[i];
        out += " [" + p.thread + "]=" + std::to_string(p.pending);
    }
    out += " pool activity (pending/outside/client push,pop/ours push,pop):";
    for (std::size_t i = 0; i < pools.size() && i < 8; ++i) {
        const auto& p = pools[i];
        out += " [" + p.thread + "]=" + std::to_string(p.pending) + "/" + std::to_string(p.outside) + "/" +
               std::to_string(p.client_pushes) + "," + std::to_string(p.client_pops) + "/" +
               std::to_string(p.our_pushes) + "," + std::to_string(p.our_pops);
    }
    out += " outside any pool (thread site class=count):";
    for (const auto& o : objc::outside_pool_sites(16)) {
        char where[96];
        Dl_info info{};
        if (o.site != nullptr && dladdr(o.site, &info) != 0 && info.dli_fname != nullptr) {
            std::snprintf(
                where, sizeof where, "%s+0x%zx", std::filesystem::path(info.dli_fname).filename().c_str(),
                static_cast<std::size_t>(static_cast<const char*>(o.site) - static_cast<const char*>(info.dli_fbase)));
        } else {
            std::snprintf(where, sizeof where, "%p", o.site);
        }
        out += " [" + o.thread + "] " + where + " " + o.cls + "=" + std::to_string(o.count) + ";";
    }
    return out;
}

void Report(std::uint64_t elapsed) {
    std::size_t commit = 0;
    std::size_t peak = 0;
    const bool mimalloc = client_heap(&commit, &peak);
    const struct mallinfo2 host = mallinfo2();
    std::size_t fds = 0;
    std::error_code error;
    for (auto it = std::filesystem::directory_iterator("/proc/self/fd", error);
         !error && it != std::filesystem::directory_iterator(); it.increment(error)) {
        ++fds;
    }
    std::fprintf(
        stderr,
        "[memory] epoch=%lld t=%llus%s fds=%zu client_heap=%s%lld/peak %lldMiB host_heap=%.0f/arena %.0fMiB%s\n",
        static_cast<long long>(std::time(nullptr)), static_cast<unsigned long long>(elapsed), ProcStatus().c_str(), fds,
        mimalloc ? "" : "?", static_cast<long long>(static_cast<std::int64_t>(commit) / (1 << 20)),
        static_cast<long long>(static_cast<std::int64_t>(peak) / (1 << 20)),
        static_cast<double>(host.uordblks + host.hblkhd) / kMiB, static_cast<double>(host.arena + host.hblkhd) / kMiB,
        GpuHeaps().c_str());
    std::fprintf(stderr, "[memory] t=%llus%s\n", static_cast<unsigned long long>(elapsed), Mappings().c_str());
    std::fprintf(stderr, "[memory] t=%llus%s\n", static_cast<unsigned long long>(elapsed), TopClasses().c_str());
}

}

void LabelClientMapping(void* address, std::size_t length, int tag) {
    static const bool on = std::getenv("NIGHTCAP_MEMORY_REPORT") != nullptr;
    if (!on || address == nullptr || address == MAP_FAILED) return;
    char name[32];
    std::snprintf(name, sizeof name, "client-tag%d", tag);
    prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, reinterpret_cast<unsigned long>(address), length,
          reinterpret_cast<unsigned long>(name));
}

void StartMemoryReport(unsigned seconds) {
    if (seconds == 0) return;
    std::thread([seconds] {
        const auto start = std::chrono::steady_clock::now();
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(seconds));
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start);
            Report(static_cast<std::uint64_t>(elapsed.count()));
        }
    }).detach();
}

}
