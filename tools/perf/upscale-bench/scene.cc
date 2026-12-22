// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "scene.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <thread>

namespace nightcap::upscale::bench {
namespace {

struct Hit {
    std::array<float, 3> colour;
    float distance;  // 0: the sky
    bool walker = false;
};

float Fract(float v) { return v - std::floor(v); }

std::array<float, 2> Rotate(float x, float y, float degrees) {
    const float a = degrees * 3.14159265F / 180.0F;
    return {x * std::cos(a) - y * std::sin(a), x * std::sin(a) + y * std::cos(a)};
}

// Nearest first; the far stripes are finer than two pixels.
Hit Trace(const Shot& shot, float px, float py) {
    const float nx = 2.0F * px / static_cast<float>(shot.width) - 1.0F;
    const float ny = 1.0F - 2.0F * py / static_cast<float>(shot.height);
    {
        constexpr float z = 2.5F;
        const float wx = shot.camera_x + nx * z, wy = ny * z;
        if (std::abs(wx) < 3.0F && std::abs(wy - (0.3F * wx + 0.25F)) < 0.0012F) return {{0.95F, 0.95F, 0.9F}, z};
        if (wy > -0.9F && wy < 1.6F && Fract((wx + 10.0F) / 0.7F) < 0.03F) return {{0.3F, 0.2F, 0.12F}, z};
        if (wy < -0.7F + 0.04F * wx) return {{0.75F, 0.32F, 0.2F}, z};
    }
    if (shot.walker) {
        // White skin, a black fringe, dark striped clothes and sloped arms.
        constexpr float z = 4.0F;
        const float wx = shot.camera_x + nx * z - *shot.walker, wy = ny * z;
        if (std::abs(wx) < 0.18F && wy >= 0.5F && wy < 0.9F) {
            const bool eye = std::abs(std::abs(wx) - 0.07F) < 0.02F && std::abs(wy - 0.72F) < 0.035F;
            const bool mouth = std::abs(wx) < 0.07F && std::abs(wy - 0.6F) < 0.01F;
            const bool hair = wy > 0.74F + 0.08F * Fract(wx / 0.045F);
            return {eye || mouth || hair ? std::array{0.03F, 0.03F, 0.03F} : std::array{0.95F, 0.93F, 0.92F}, z, true};
        }
        if (const float out = std::abs(wx) - 0.35F;
            out >= 0.0F && out < 0.6F && std::abs(wy - (0.35F - 0.3F * out)) < 0.07F) {
            return {{0.92F, 0.91F, 0.9F}, z, true};
        }
        if (std::abs(wx) < 0.35F && wy > -1.0F && wy < 0.5F) {
            return {Fract(wy / 0.09F) < 0.2F ? std::array{0.5F, 0.12F, 0.15F} : std::array{0.1F, 0.1F, 0.13F}, z, true};
        }
    }
    {
        constexpr float z = 8.0F;
        const float wx = shot.camera_x + nx * z, wy = ny * z;
        if (wx < 3.0F && wy > -3.0F) {
            const auto [u, v] = Rotate(wx, wy, 20.0F);
            const bool light =
                (static_cast<int>(std::floor(u / 0.25F)) + static_cast<int>(std::floor(v / 0.25F))) % 2 == 0;
            return {light ? std::array{0.85F, 0.85F, 0.8F} : std::array{0.12F, 0.15F, 0.2F}, z};
        }
    }
    {
        constexpr float z = 30.0F;
        const float wx = shot.camera_x + nx * z, wy = ny * z;
        if (wy < 12.0F) {
            const auto [u, v] = Rotate(wx, wy, 7.0F);
            return {Fract(u / 0.11F) < 0.5F ? std::array{0.8F, 0.75F, 0.6F} : std::array{0.2F, 0.22F, 0.3F}, z};
        }
    }
    return {{0.35F + 0.2F * ny, 0.55F + 0.2F * ny, 0.85F}, 0.0F};
}

void Rows(std::uint32_t height, const std::function<void(std::uint32_t)>& row) {
    const unsigned threads = std::max(1U, std::thread::hardware_concurrency());
    std::vector<std::jthread> pool;
    for (unsigned t = 0; t < threads; ++t) {
        pool.emplace_back([&, t] {
            for (std::uint32_t y = t; y < height; y += threads) row(y);
        });
    }
}

std::uint32_t Pack(const std::array<float, 3>& c) {
    const auto q = [](float v) { return static_cast<std::uint32_t>(std::lround(std::clamp(v, 0.0F, 1.0F) * 1023.0F)); };
    return q(c[0]) | (q(c[1]) << 10) | (q(c[2]) << 20) | (3U << 30);
}

}  // namespace

std::uint16_t ToHalf(float value) {
    const float size = std::abs(value);
    const std::uint32_t bits = size < 0x1p-14F ? static_cast<std::uint32_t>(std::lround(size * 0x1p24F))
                                               : (std::bit_cast<std::uint32_t>(size) - (112U << 23) + 0x1000U) >> 13;
    return static_cast<std::uint16_t>(bits | (std::signbit(value) ? 0x8000U : 0U));
}

void DrawAliased(const Shot& shot, std::uint32_t* colour, float* depth, std::uint16_t* motion) {
    Rows(shot.height, [&](std::uint32_t y) {
        for (std::uint32_t x = 0; x < shot.width; ++x) {
            const Hit hit = Trace(shot, static_cast<float>(x) + 0.5F - shot.jitter[0],
                                  static_cast<float>(y) + 0.5F - shot.jitter[1]);
            const std::size_t i = std::size_t{y} * shot.width + x;
            colour[i] = Pack(hit.colour);
            depth[i] = hit.distance > 0.0F ? 0.1F / hit.distance : 0.0F;
            // The game draws motion only for characters that moved.
            const bool moved = hit.walker && shot.walker_moved != 0.0F;
            motion[i * 4] = ToHalf(moved ? 0.5F * (shot.camera_moved - shot.walker_moved) / hit.distance : 0.0F);
            motion[i * 4 + 1] = 0;
            motion[i * 4 + 2] = ToHalf(moved ? depth[i] : 0.0F);
            motion[i * 4 + 3] = 0;
        }
    });
}

std::vector<std::uint8_t> DrawReference(const Shot& shot, int grid) {
    std::vector<std::uint8_t> out(std::size_t{shot.width} * shot.height * 4);
    Rows(shot.height, [&](std::uint32_t y) {
        for (std::uint32_t x = 0; x < shot.width; ++x) {
            std::array<float, 3> sum{};
            int walker = 0;
            for (int sy = 0; sy < grid; ++sy) {
                for (int sx = 0; sx < grid; ++sx) {
                    const Hit hit =
                        Trace(shot, static_cast<float>(x) + (static_cast<float>(sx) + 0.5F) / static_cast<float>(grid),
                              static_cast<float>(y) + (static_cast<float>(sy) + 0.5F) / static_cast<float>(grid));
                    for (std::size_t c = 0; c < 3; ++c) sum[c] += hit.colour[c];
                    walker += hit.walker ? 1 : 0;
                }
            }
            std::uint8_t* p = &out[(std::size_t{y} * shot.width + x) * 4];
            for (std::size_t c = 0; c < 3; ++c) {
                const float mean = sum[c] / static_cast<float>(grid * grid);
                p[c] = static_cast<std::uint8_t>(std::lround(std::clamp(mean, 0.0F, 1.0F) * 255.0F));
            }
            p[3] = static_cast<std::uint8_t>(255 * walker / (grid * grid));
        }
    });
    return out;
}

}  // namespace nightcap::upscale::bench
