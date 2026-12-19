// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_METAL_BLOOM_SCALE_H_
#define NIGHTCAP_SRC_METAL_BLOOM_SCALE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "nightcap/air/translate.h"
#include "nightcap/base/result.h"

namespace nightcap::metal {

class Function;
struct StageBindings;

struct PackShader {
    std::string_view name;
    std::span<const std::byte> metallib;
};

// `path` mapped read-only; empty if it cannot be. munmap it when done, or keep it.
std::span<const std::byte> MapFile(const std::filesystem::path& path);

// Every variant in `pack` (shaders_metal_osx.pack) of the shaders `names`.
Result<std::vector<PackShader>> ReadShaderPack(std::span<const std::byte> pack,
                                               std::span<const std::string_view> names);

// The intensities scaled last, by address: one still holding what was
// written there is not scaled again.
struct BloomMemo {
    struct Written {
        const std::byte* at = nullptr;
        float value = 0.0F;
    };
    std::array<Written, 8> written{};
    std::size_t next = 0;
};
float ScaleOnce(BloomMemo& memo, std::byte* at, float strength);

// A constant the client sets to `k` / the size it asked for, set once to `k` /
// the size made. Writing it again changes nothing, however many blocks the
// client keeps it in. kUnknown: it was neither, and is left.
enum class Fit { kFitted, kAlready, kUnknown };
Fit FitInverseSize(std::byte* at, float k, std::uint32_t asked, std::uint32_t made);
// Raising it again leaves it, so it needs no memo.
float RaiseThreshold(std::byte* at, float floor);

std::optional<std::uint32_t> BloomParamsSlot(const Function& fragment, const air::EntryPoint& entry);
// Before a draw whose pipeline has a bloom slot.
void ScaleBloom(const StageBindings& fragment, std::uint32_t slot);

}

#endif
