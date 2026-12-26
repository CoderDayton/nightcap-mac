// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "uniform_blocks.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <vector>

#include "llvm.h"

namespace nightcap::air {
namespace {

// An HLSL structured buffer is declared as an array of one, however many it holds, and its size is that one's.
bool LeavesItsArray(LLVMValueRef gep) {
    LLVMTypeRef type = LLVMGetGEPSourceElementType(gep);
    for (unsigned i = 2; i < static_cast<unsigned>(LLVMGetNumOperands(gep)); ++i) {
        const LLVMValueRef index = LLVMGetOperand(gep, i);
        const bool constant = LLVMIsAConstantInt(index) != nullptr;
        switch (LLVMGetTypeKind(type)) {
        case LLVMStructTypeKind:
            if (!constant) return true;
            type = LLVMStructGetTypeAtIndex(type, static_cast<unsigned>(LLVMConstIntGetZExtValue(index)));
            break;
        case LLVMArrayTypeKind: {
            const std::uint64_t length = LLVMGetArrayLength2(type);
            if (constant ? LLVMConstIntGetZExtValue(index) >= length : length < 2) return true;
            type = LLVMGetElementType(type);
            break;
        }
        case LLVMVectorTypeKind: type = LLVMGetElementType(type); break;
        default: return true;
        }
    }
    return false;
}

std::optional<std::uint32_t> ReadsOf(LLVMValueRef pointer) {
    std::uint32_t reads = 0;
    for (LLVMUseRef use = LLVMGetFirstUse(pointer); use != nullptr; use = LLVMGetNextUse(use)) {
        const LLVMValueRef user = LLVMGetUser(use);
        const LLVMOpcode opcode = LLVMGetInstructionOpcode(user);
        if (opcode == LLVMLoad) {
            ++reads;
            continue;
        }
        std::optional<std::uint32_t> through;
        if (opcode == LLVMGetElementPtr) {
            const LLVMValueRef step = LLVMGetOperand(user, 1);
            const bool first = LLVMIsAConstantInt(step) != nullptr && LLVMConstIntGetZExtValue(step) == 0;
            if (first && !LeavesItsArray(user)) through = ReadsOf(user);
        } else if (opcode == LLVMBitCast || opcode == LLVMAddrSpaceCast) {
            through = ReadsOf(user);
        } else if (opcode == LLVMCall) {
            std::size_t length = 0;
            const char* const name = LLVMGetValueName2(LLVMGetCalledValue(user), &length);
            if (std::string_view(name, length).starts_with("llvm.")) through = 1;
        }
        if (!through) return std::nullopt;
        reads += *through;
    }
    return reads;
}

}  // namespace

void ChooseUniformBlocks(Module::Entry& entry, const UniformLimits& limits) {
    struct Candidate {
        Argument* argument;
        std::uint32_t reads;
    };
    std::vector<Candidate> candidates;
    std::vector<Argument>& arguments = entry.reflection.arguments;
    for (unsigned i = 0; i < arguments.size(); ++i) {
        Argument& argument = arguments[i];
        if (argument.kind != Argument::Kind::kBuffer || argument.access != Access::kRead) continue;
        const std::uint32_t size = argument.buffer_size;
        if (size == 0 || size % 16 != 0 || size > limits.most_bytes) continue;
        const std::optional<std::uint32_t> reads = ReadsOf(LLVMGetParam(entry.function, i));
        if (reads.value_or(0) != 0) candidates.push_back({&argument, *reads});
    }
    std::ranges::stable_sort(candidates, std::ranges::greater{}, &Candidate::reads);
    if (candidates.size() > limits.most_blocks) candidates.resize(limits.most_blocks);
    for (const Candidate& candidate : candidates) candidate.argument->uniform = true;
}

}  // namespace nightcap::air
