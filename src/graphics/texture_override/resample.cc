// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "resample.h"

#include <algorithm>
#include <array>
#include <utility>

namespace nightcap::graphics::texture {
namespace {

struct Span {
    std::uint32_t begin;
    std::uint32_t end;
};

std::vector<Span> Spans(std::uint32_t source, std::uint32_t target) {
    std::vector<Span> spans(target);
    for (std::uint32_t i = 0; i < target; ++i) {
        const auto begin = static_cast<std::uint32_t>(std::uint64_t{i} * source / target);
        const auto end = static_cast<std::uint32_t>(std::uint64_t{i + 1} * source / target);
        spans[i] = {begin, std::max(begin + 1, end)};
    }
    return spans;
}

}

bool ResampleRgba(const RgbaImage& source, std::uint32_t width, std::uint32_t height, RgbaImage& out) {
    if (source.width == 0 || source.height == 0 || width == 0 || height == 0 ||
        source.pixels.size() < std::size_t{source.width} * source.height * 4) {
        return false;
    }
    out.width = width;
    out.height = height;
    if (width == source.width && height == source.height) {
        const std::uint8_t* begin = source.pixels.data();
        out.pixels.assign(begin, begin + std::size_t{width} * height * 4);
        return true;
    }
    out.pixels.assign(std::size_t{width} * height * 4, 0);
    const std::vector<Span> columns = Spans(source.width, width);
    const std::vector<Span> rows = Spans(source.height, height);
    const std::uint8_t* in = source.pixels.data();
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            std::array<std::uint64_t, 3> colour{};
            std::uint64_t alpha = 0;
            const std::uint64_t count =
                std::uint64_t{rows[y].end - rows[y].begin} * (columns[x].end - columns[x].begin);
            for (std::uint32_t sy = rows[y].begin; sy < rows[y].end; ++sy) {
                const std::uint8_t* row = in + std::size_t{sy} * source.width * 4;
                for (std::uint32_t sx = columns[x].begin; sx < columns[x].end; ++sx) {
                    const std::uint8_t* p = row + std::size_t{sx} * 4;
                    alpha += p[3];
                    for (std::size_t ch = 0; ch < 3; ++ch) colour[ch] += std::uint64_t{p[ch]} * p[3];
                }
            }
            std::uint8_t* o = out.pixels.data() + (std::size_t{y} * width + x) * 4;
            o[3] = static_cast<std::uint8_t>((alpha + count / 2) / count);
            if (alpha == 0) continue;
            for (std::size_t ch = 0; ch < 3; ++ch) {
                o[ch] = static_cast<std::uint8_t>(std::min<std::uint64_t>(255, (colour[ch] + alpha / 2) / alpha));
            }
        }
    }
    return true;
}

std::uint32_t FullMipCount(std::uint32_t width, std::uint32_t height) {
    std::uint32_t levels = 1;
    for (std::uint32_t size = std::max(width, height); size > 1; size >>= 1) ++levels;
    return levels;
}

std::vector<RgbaImage> BuildMipChain(RgbaImage level0, std::uint32_t levels) {
    std::vector<RgbaImage> chain;
    if (level0.width == 0 || level0.height == 0) return chain;
    levels = std::clamp<std::uint32_t>(levels, 1, FullMipCount(level0.width, level0.height));
    chain.reserve(levels);
    chain.push_back(std::move(level0));
    while (chain.size() < levels) {
        const RgbaImage& previous = chain.back();
        RgbaImage next;
        if (!ResampleRgba(previous, std::max(1u, previous.width / 2), std::max(1u, previous.height / 2), next)) break;
        chain.push_back(std::move(next));
    }
    return chain;
}

}
