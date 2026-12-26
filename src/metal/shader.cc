// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/metal/shader.h"

#include "nightcap/perf/trace.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <utility>

namespace nightcap::metal {
namespace {

// A pipeline's two stages share the device's count. Fragment shaders run most, so they get more of it.
air::UniformLimits LimitsFor(const DeviceCapabilities& capabilities, air::Stage stage) {
    const std::uint32_t all = std::min(capabilities.uniform_blocks, kMostUniformBlocks);
    const std::uint32_t fragment = all * 5 / 8;
    const std::uint32_t share = stage == air::Stage::kFragment ? fragment
                                : stage == air::Stage::kVertex ? all - fragment
                                                               : all;
    return {share, capabilities.uniform_bytes};
}

}  // namespace

Function::~Function() {
    for (const std::optional<Result<Compiled>>& compiled : compiled_) {
        if (compiled && *compiled && (*compiled)->module != VK_NULL_HANDLE) {
            vkDestroyShaderModule(device_->vulkan().device(), (*compiled)->module, nullptr);
        }
    }
}

Result<const Function::Compiled*> Function::Compile(bool uniform) {
    const std::lock_guard guard(lock_);
    std::optional<Result<Compiled>>& kept = compiled_[uniform ? 1 : 0];
    if (!kept) {
        const perf::TraceScope zone(perf::ActiveProfileTrace(), "translate shader", "pipeline");
        const auto started = std::chrono::steady_clock::now();
        kept = [&]() -> Result<Compiled> {
            const air::UniformLimits limits =
                uniform ? LimitsFor(device_->capabilities(), source_.stage) : air::UniformLimits{};
            NIGHTCAP_TRY(shader, air::Translate(source_.bitcode, source_.name, limits));
            Compiled compiled;
            VkShaderModuleCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            info.codeSize = shader.spirv.size() * sizeof(std::uint32_t);
            info.pCode = shader.spirv.data();
            const VkResult result = vkCreateShaderModule(device_->vulkan().device(), &info, nullptr, &compiled.module);
            if (result != VK_SUCCESS)
                return fail("Vulkan refused shader " + source_.name + ": " + std::to_string(result));
            compiled.entry = std::move(shader.entry);
            return compiled;
        }();
        const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - started;
        // A frame at 60 Hz is 16.7 ms: a translation that eats most of one is
        // worth seeing on a slow machine.
        if (took.count() > 10.0) {
            std::fprintf(stderr, "  [metal] shader %s translated in %.1f ms\n", source_.name.c_str(), took.count());
        }
    }
    if (!*kept) return std::unexpected(kept->error());
    return &**kept;
}

Result<std::shared_ptr<Library>> Library::Create(std::shared_ptr<Device> device, std::span<const std::byte> data) {
    const perf::TraceScope zone(perf::ActiveProfileTrace(), "read metallib", "pipeline");
    // The functions' bitcode points into this copy.
    const auto kept = std::make_shared<const std::vector<std::byte>>(data.begin(), data.end());
    NIGHTCAP_TRY(sources, air::ReadMetallib(*kept));
    std::shared_ptr<Library> library(new Library());
    for (air::LibraryFunction& source : sources) {
        std::shared_ptr<Function> function(new Function());
        function->device_ = device;
        function->data_ = kept;
        function->source_ = std::move(source);
        library->functions_.push_back(std::move(function));
    }
    return library;
}

std::uint64_t BitcodeFingerprint(std::span<const std::byte> bitcode) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const std::byte byte : bitcode) hash = (hash ^ static_cast<std::uint8_t>(byte)) * 0x100000001b3ULL;
    return hash;
}

std::uint64_t Function::Fingerprint() const { return BitcodeFingerprint(source_.bitcode); }

std::shared_ptr<Function> Library::Find(std::string_view name) const {
    for (const std::shared_ptr<Function>& function : functions_) {
        if (function->name() == name) return function;
    }
    return nullptr;
}

}
