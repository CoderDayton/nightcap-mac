// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_TESTS_AIR_ASSEMBLY_H_
#define NIGHTCAP_TESTS_AIR_ASSEMBLY_H_

#include <llvm-c/BitWriter.h>
#include <llvm-c/Core.h>
#include <llvm-c/IRReader.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/air/metallib.h"

namespace nightcap::air {

// Shaders for tests are written as LLVM assembly, in the shape Apple's
// compiler gives AIR. Empty, with the parser's message in `error`, when the
// text does not parse.
inline std::vector<std::byte> Assemble(std::string_view text, std::string* error = nullptr) {
    std::vector<std::byte> bitcode;
    const LLVMContextRef context = LLVMContextCreate();
    // The parser takes the buffer, whether or not it succeeds.
    const LLVMMemoryBufferRef source = LLVMCreateMemoryBufferWithMemoryRangeCopy(text.data(), text.size(), "shader");
    LLVMModuleRef module = nullptr;
    char* message = nullptr;
    if (LLVMParseIRInContext(context, source, &module, &message) == 0) {
        const LLVMMemoryBufferRef written = LLVMWriteBitcodeToMemoryBuffer(module);
        bitcode.resize(LLVMGetBufferSize(written));
        std::memcpy(bitcode.data(), LLVMGetBufferStart(written), bitcode.size());
        LLVMDisposeMemoryBuffer(written);
        LLVMDisposeModule(module);
    } else if (error != nullptr && message != nullptr) {
        *error = message;
    }
    LLVMDisposeMessage(message);
    LLVMContextDispose(context);
    return bitcode;
}

// A metallib of one function, with the sections ReadMetallib reads.
inline std::vector<std::byte> WrapMetallib(std::string_view name, Stage stage, std::span<const std::byte> bitcode) {
    std::vector<std::byte> out(0x58);
    const auto put = [&out](const void* data, std::size_t size) {
        const auto* bytes = static_cast<const std::byte*>(data);
        out.insert(out.end(), bytes, bytes + size);
    };
    const auto tag = [&](const char* id, const void* data, std::size_t size) {
        const auto length = static_cast<std::uint16_t>(size);
        put(id, 4);
        put(&length, 2);
        put(data, size);
    };
    const auto put_at = [&out](std::size_t at, std::uint64_t value) { std::memcpy(out.data() + at, &value, 8); };

    const std::uint32_t count = 1;
    put(&count, 4);
    const std::size_t entry = out.size();
    put(&count, 4);
    const std::string terminated = std::string(name) + '\0';
    tag("NAME", terminated.data(), terminated.size());
    const auto type = static_cast<std::uint8_t>(stage);
    tag("TYPE", &type, 1);
    const std::uint64_t offsets[3] = {};
    tag("OFFT", offsets, sizeof(offsets));
    const std::uint64_t size = bitcode.size();
    tag("MDSZ", &size, 8);
    put("ENDT", 4);
    const auto entry_size = static_cast<std::uint32_t>(out.size() - entry);
    std::memcpy(out.data() + entry, &entry_size, 4);

    std::memcpy(out.data(), "MTLB", 4);
    put_at(0x18, 0x58);
    put_at(0x20, out.size() - 0x58 - 4);
    put_at(0x48, out.size());
    put_at(0x50, bitcode.size());
    put(bitcode.data(), bitcode.size());
    put_at(0x10, out.size());
    return out;
}

}

#endif
