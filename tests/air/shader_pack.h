// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TESTS_AIR_SHADER_PACK_H_
#define NIGHTCAP_TESTS_AIR_SHADER_PACK_H_

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <vector>

namespace nightcap::air {

// The client's `shaders_metal_osx.pack`, named by NIGHTCAP_SHADER_PACK at
// configure time. Empty when it was not given.
inline const std::vector<std::byte>& ShaderPack() {
    static const std::vector<std::byte> pack = [] {
        std::vector<std::byte> bytes;
#ifdef NIGHTCAP_SHADER_PACK
        std::ifstream in(NIGHTCAP_SHADER_PACK, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        bytes.resize(text.size());
        std::memcpy(bytes.data(), text.data(), text.size());
#endif
        return bytes;
    }();
    return pack;
}

// Each metallib in the pack: they start at "MTLB" and carry their size.
inline std::vector<std::span<const std::byte>> PackMetallibs() {
    const std::span<const std::byte> pack = ShaderPack();
    std::vector<std::span<const std::byte>> out;
    for (std::size_t at = 0; at + 0x18 <= pack.size();) {
        if (std::memcmp(pack.data() + at, "MTLB", 4) != 0) {
            ++at;
            continue;
        }
        std::uint64_t size = 0;
        std::memcpy(&size, pack.data() + at + 0x10, sizeof(size));
        if (size < 0x58 || size > pack.size() - at) break;
        out.push_back(pack.subspan(at, size));
        at += size;
    }
    return out;
}

}  // namespace nightcap::air

#endif
