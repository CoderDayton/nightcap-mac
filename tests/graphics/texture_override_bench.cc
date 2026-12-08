// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <vector>

#include "catalog.h"
#include "nightcap/graphics/texture_override.h"
#include "png_io.h"
#include "resample.h"

namespace {

using namespace nightcap::graphics;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr std::uint32_t kSide = 1024;
constexpr std::size_t kLevelBytes = std::size_t{kSide} * kSide * 4;

double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

std::vector<std::uint8_t> Level(std::uint8_t seed) {
    std::vector<std::uint8_t> out(kLevelBytes);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>(seed + (i >> 10));
    return out;
}

RgbaImage Png(std::uint8_t seed) {
    RgbaImage image{kSide, kSide, std::vector<std::uint8_t>(kLevelBytes)};
    for (std::size_t i = 0; i < image.pixels.size(); ++i) image.pixels[i] = static_cast<std::uint8_t>(seed ^ (i >> 12));
    return image;
}

class TimedTarget : public OverrideTarget {
public:
    nightcap::Result<void> Show(const Replacement&) override {
        shown_at.store(Clock::now().time_since_epoch().count(), std::memory_order_release);
        return {};
    }
    void Hide() override {}
    std::atomic<Clock::rep> shown_at{0};
};

double Median(std::vector<double> values) {
    if (values.empty()) return 0;
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

void Scenario(const char* name, const fs::path& pack, bool prefetch, bool resolve,
              const std::vector<std::vector<std::uint8_t>>& levels) {
    TextureOverrideOptions options;
    options.prefetch = prefetch;
    const TextureOverrides overrides(pack, {}, options);
    const auto prefetch_start = Clock::now();
    overrides.WaitPrefetched();
    const double prefetch_ms = Ms(Clock::now() - prefetch_start);
    std::vector<double> upload_us, ready_ms;
    int shown_at_bind = 0, matched = 0;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        auto target = std::make_shared<TimedTarget>();
        auto session = overrides.Attach({TexelLayout::kRgba8, kSide, kSide, 11}, target);
        auto bytes = std::make_shared<const std::vector<std::uint8_t>>(levels[i]);
        overrides.NewFrame();
        const auto start = Clock::now();
        session->LevelZeroUploaded({bytes, bytes->data(), kSide * 4});
        upload_us.push_back(Ms(Clock::now() - start) * 1000);
        if (resolve) session->ResolveBeforeUse();
        const bool shown_now = target->shown_at.load(std::memory_order_acquire) != 0;
        overrides.WaitIdle();
        const Clock::rep shown = target->shown_at.load(std::memory_order_acquire);
        if (shown == 0) continue;
        ++matched;
        shown_at_bind += shown_now ? 1 : 0;
        ready_ms.push_back(Ms(Clock::duration(shown) - start.time_since_epoch()));
    }
    const FirstUseStats stats = overrides.first_use_stats();
    std::printf(
        "%s: prefetch %.0f ms; game thread %.1f us/upload; upload->ready median %.2f ms max %.2f ms; "
        "first bind drew the override %d/%d; binds waited %llu (mean %.2f ms, max %.2f ms, timeouts %llu)\n",
        name, prefetch_ms, Median(upload_us), Median(ready_ms),
        ready_ms.empty() ? 0 : *std::max_element(ready_ms.begin(), ready_ms.end()), shown_at_bind, matched,
        static_cast<unsigned long long>(stats.waits),
        stats.waits ? static_cast<double>(stats.waited_ns) / 1e6 / static_cast<double>(stats.waits) : 0.0,
        static_cast<double>(stats.max_wait_ns) / 1e6, static_cast<unsigned long long>(stats.timeouts));
}

template <typename F>
double MedianMs(int runs, F&& body) {
    std::vector<double> times;
    for (int i = 0; i < runs; ++i) {
        const auto start = Clock::now();
        body(i);
        times.push_back(Ms(Clock::now() - start));
    }
    std::sort(times.begin(), times.end());
    return times[times.size() / 2];
}

}

int main() {
    const fs::path root = fs::temp_directory_path() / ("nightcap-override-bench-" + std::to_string(::getpid()));
    const fs::path pack = root / "pack";
    fs::create_directories(pack);

    const std::vector<std::uint8_t> matched = Level(0);
    const OverrideKey key{texture::HashBytes(matched.data(), matched.size()), kSide, kSide};
    if (!texture::WritePng(pack / texture::OverrideFileName(key), Png(0))) return 1;

    const double hash_ms = MedianMs(15, [&](int) {
        volatile std::uint64_t sink = texture::HashRows(matched.data(), kSide * 4, kSide * 4, kSide);
        (void)sink;
    });
    const double decode_ms = MedianMs(5, [&](int) { (void)texture::ReadPng(pack / texture::OverrideFileName(key)); });
    const RgbaImage decoded = *texture::ReadPng(pack / texture::OverrideFileName(key));
    const double mips_ms = MedianMs(5, [&](int) { (void)texture::BuildMipChain(decoded, 11); });
    std::printf("before (sync on the upload thread): hash %.2f ms unmatched; hash+decode+mips %.2f ms matched\n",
                hash_ms, hash_ms + decode_ms + mips_ms);

    {
        const fs::path twenty = root / "twenty";
        fs::create_directories(twenty);
        std::vector<std::vector<std::uint8_t>> levels;
        for (int i = 0; i < 20; ++i) {
            levels.push_back(Level(static_cast<std::uint8_t>(i + 1)));
            if (i % 2 != 0) continue;
            const OverrideKey each{texture::HashBytes(levels.back().data(), levels.back().size()), kSide, kSide};
            if (!texture::WritePng(twenty / texture::OverrideFileName(each), Png(static_cast<std::uint8_t>(i))))
                return 1;
        }
        Scenario("late swap, no prefetch (old flow)", twenty, false, false, levels);
        Scenario("first-use wait, no prefetch", twenty, false, true, levels);
        Scenario("first-use wait + prefetch", twenty, true, true, levels);
    }

    const fs::path many = root / "many";
    fs::create_directories(many);
    std::vector<OverrideKey> keys;
    for (int i = 0; i < 200; ++i) {
        const OverrideKey each{static_cast<std::uint64_t>(i + 1) * std::uint64_t{0x9E3779B97F4A7C15}, kSide, kSide};
        if (!texture::WritePng(many / texture::OverrideFileName(each), Png(static_cast<std::uint8_t>(i)))) return 1;
        keys.push_back(each);
    }
    texture::Catalog catalog(many, TextureOverrideOptions{}.decode_cache_bytes);
    std::size_t peak = 0;
    for (const OverrideKey& each : keys) {
        (void)catalog.Load(each);
        peak = std::max(peak, catalog.cached_bytes());
    }
    std::printf("decode cache, 200 files of 1024x1024: peak %.1f MiB, now %.1f MiB (unbounded: %.1f MiB)\n",
                static_cast<double>(peak) / (1 << 20), static_cast<double>(catalog.cached_bytes()) / (1 << 20),
                200.0 * kLevelBytes / (1 << 20));
    fs::remove_all(root);
    return 0;
}
