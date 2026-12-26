// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_METAL_SHADER_H_
#define NIGHTCAP_METAL_SHADER_H_

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/air/translate.h"
#include "nightcap/base/result.h"
#include "nightcap/metal/device.h"

namespace nightcap::metal {

// FNV-1a of a function's bitcode, as ReadMetallib gives it.
std::uint64_t BitcodeFingerprint(std::span<const std::byte> bitcode);

// Uniform blocks one pipeline binds, whatever more the device allows.
inline constexpr std::uint32_t kMostUniformBlocks = 16;

class Function final {
public:
    struct Compiled {
        air::EntryPoint entry;
        VkShaderModule module = VK_NULL_HANDLE;
    };

    ~Function();
    Function(const Function&) = delete;
    Function& operator=(const Function&) = delete;

    const std::string& name() const { return source_.name; }
    air::Stage stage() const { return source_.stage; }
    // FNV-1a of the function's bitcode: the same shader across runs.
    std::uint64_t Fingerprint() const;
    // Translated to SPIR-V on first use, from any thread. The result is kept,
    // a failure included: the client makes thousands of functions and uses
    // few. `uniform` reads the settings it can as uniform buffers.
    Result<const Compiled*> Compile(bool uniform = true);

private:
    friend class Library;
    Function() = default;

    std::shared_ptr<Device> device_;
    std::shared_ptr<const std::vector<std::byte>> data_;
    air::LibraryFunction source_;
    std::mutex lock_;
    // By `uniform`.
    std::array<std::optional<Result<Compiled>>, 2> compiled_;
};

class Library final {
public:
    static Result<std::shared_ptr<Library>> Create(std::shared_ptr<Device> device, std::span<const std::byte> data);

    const std::vector<std::shared_ptr<Function>>& functions() const { return functions_; }
    // Null when the library has no such function.
    std::shared_ptr<Function> Find(std::string_view name) const;

private:
    Library() = default;

    std::vector<std::shared_ptr<Function>> functions_;
};

}

#endif
