// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <bit>
#include <set>

#include "translator.h"

namespace nightcap::air {
namespace {

bool IsGep(LLVMValueRef value) {
    if (LLVMIsAGetElementPtrInst(value) != nullptr) return true;
    return LLVMIsAConstantExpr(value) != nullptr && LLVMGetConstOpcode(value) == LLVMGetElementPtr;
}

bool IsPointerCast(LLVMValueRef value) {
    if (LLVMIsACastInst(value) != nullptr) return true;
    if (LLVMIsAConstantExpr(value) == nullptr) return false;
    const LLVMOpcode opcode = LLVMGetConstOpcode(value);
    return opcode == LLVMBitCast || opcode == LLVMAddrSpaceCast;
}

// Whether `instruction`'s value is needed where its own block's SPIR-V id
// may not reach.
bool UsedOutsideItsBlock(LLVMValueRef instruction) {
    const LLVMBasicBlockRef block = LLVMGetInstructionParent(instruction);
    for (LLVMUseRef use = LLVMGetFirstUse(instruction); use != nullptr; use = LLVMGetNextUse(use)) {
        const LLVMValueRef user = LLVMGetUser(use);
        if (LLVMIsAPHINode(user) != nullptr || LLVMGetInstructionParent(user) != block) return true;
    }
    return false;
}

}  // namespace

Spirv::Id Translator::Bad(std::string message) {
    if (error_.empty()) error_ = std::move(message);
    return 0;
}

Translator::Shape Translator::ShapeOf(LLVMTypeRef type) {
    Shape shape;
    switch (LLVMGetTypeKind(type)) {
    case LLVMVoidTypeKind: break;
    case LLVMIntegerTypeKind:
        shape.bits = LLVMGetIntTypeWidth(type);
        shape.kind = shape.bits == 1 ? Shape::Kind::kBool : Shape::Kind::kInt;
        if (shape.bits > 64) Bad("an integer wider than 64 bits");
        break;
    case LLVMFloatTypeKind: shape.kind = Shape::Kind::kFloat; break;
    case LLVMHalfTypeKind:
        shape.kind = Shape::Kind::kHalf;
        shape.bits = 16;
        break;
    case LLVMVectorTypeKind:
        shape = ShapeOf(LLVMGetElementType(type));
        shape.count = LLVMGetVectorSize(type);
        if (shape.count > 4) Bad("a vector of more than 4 components");
        break;
    case LLVMPointerTypeKind: shape.kind = Shape::Kind::kPointer; break;
    case LLVMStructTypeKind:
    case LLVMArrayTypeKind: shape.kind = Shape::Kind::kAggregate; break;
    default: Bad("a type AIR shaders are not known to use");
    }
    return shape;
}

Spirv::Id Translator::TypeOf(const Shape& shape) {
    switch (shape.kind) {
    case Shape::Kind::kVoid: return spirv_.Void();
    case Shape::Kind::kBool: return spirv_.Vector(spirv_.Bool(), shape.count);
    case Shape::Kind::kFloat: return spirv_.Vector(spirv_.Float(), shape.count);
    case Shape::Kind::kInt:
    case Shape::Kind::kHalf:
    case Shape::Kind::kPointer: return spirv_.Vector(spirv_.Uint(), shape.count);
    case Shape::Kind::kAggregate: break;
    }
    return Bad("a struct or array used as one value");
}

Spirv::Id Translator::Splat(const Shape& shape, Id scalar_constant) {
    return spirv_.Splat(TypeOf(shape), scalar_constant, shape.count);
}

Spirv::Id Translator::Narrow(Id value, const Shape& shape) {
    if (shape.kind != Shape::Kind::kInt || shape.bits >= 32) return value;
    const Id mask = Splat(shape, spirv_.ConstantUint((1u << shape.bits) - 1));
    return spirv_.Value(spv::Op::OpBitwiseAnd, TypeOf(shape), {value, mask});
}

Spirv::Id Translator::SignExtend(Id value, const Shape& shape) {
    if (shape.kind != Shape::Kind::kInt || shape.bits >= 32) return value;
    const Id shift = Splat(shape, spirv_.ConstantUint(32 - shape.bits));
    const Id high = spirv_.Value(spv::Op::OpShiftLeftLogical, TypeOf(shape), {value, shift});
    return spirv_.Value(spv::Op::OpShiftRightArithmetic, TypeOf(shape), {high, shift});
}

Spirv::Id Translator::ConstantOf(LLVMValueRef value) {
    const LLVMTypeRef type = LLVMTypeOf(value);
    const Shape shape = ShapeOf(type);
    if (shape.kind == Shape::Kind::kAggregate || shape.kind == Shape::Kind::kPointer) {
        return Bad("a constant struct, array or pointer used as one value");
    }
    if (LLVMIsUndef(value) != 0 || LLVMIsNull(value) != 0) {
        return spirv_.Constant(TypeOf(shape), spv::Op::OpConstantNull);
    }
    if (LLVMIsAConstantInt(value) != nullptr) {
        const std::uint64_t bits = LLVMConstIntGetZExtValue(value);
        if (shape.kind == Shape::Kind::kBool) return spirv_.ConstantBool(bits != 0);
        return spirv_.ConstantUint(static_cast<std::uint32_t>(bits));
    }
    if (LLVMIsAConstantFP(value) != nullptr && shape.kind == Shape::Kind::kFloat) {
        LLVMBool inexact = 0;
        return spirv_.ConstantFloat(static_cast<float>(LLVMConstRealGetDouble(value, &inexact)));
    }
    if (LLVMGetTypeKind(type) == LLVMVectorTypeKind && LLVMIsAConstantExpr(value) == nullptr) {
        std::vector<std::uint32_t> parts;
        for (unsigned i = 0; i < shape.count; ++i) {
            const LLVMValueRef element = LLVMGetAggregateElement(value, i);
            if (element == nullptr) return Bad("a vector constant without elements");
            parts.push_back(ConstantOf(element));
        }
        return spirv_.Constant(TypeOf(shape), spv::Op::OpConstantComposite, parts);
    }
    return Bad("a constant expression");
}

void Translator::Define(LLVMValueRef instruction, Id id) {
    values_[instruction] = id;
    if (!spill_ || LLVMIsAPHINode(instruction) != nullptr || !UsedOutsideItsBlock(instruction)) return;
    const Id variable = spirv_.Local(TypeOf(LLVMTypeOf(instruction)));
    spirv_.Emit(spv::Op::OpStore, {variable, id});
    spilled_[instruction] = variable;
}

Spirv::Id Translator::Use(LLVMValueRef value) {
    if (LLVMIsAArgument(value) != nullptr) {
        const auto& known = is_entry_ ? inputs_ : values_;
        const auto found = known.find(value);
        return found == known.end() ? Bad("an argument that is not a value") : found->second;
    }
    if (LLVMIsAInstruction(value) == nullptr) return ConstantOf(value);
    const bool here = LLVMGetInstructionParent(value) == block_;
    if (here || !spill_) {
        const auto found = values_.find(value);
        return found == values_.end() ? Bad("a value used before it is computed") : found->second;
    }
    // A phi's own variable holds its value until its block runs again.
    const bool phi = LLVMIsAPHINode(value) != nullptr;
    const auto cached = block_values_.find(value);
    if (cached != block_values_.end()) return cached->second;
    const auto& variables = phi ? phis_ : spilled_;
    const auto variable = variables.find(value);
    if (variable == variables.end()) return Bad("a value used before it is computed");
    const Id loaded = spirv_.Value(spv::Op::OpLoad, TypeOf(LLVMTypeOf(value)), {variable->second});
    block_values_[value] = loaded;
    return loaded;
}

std::vector<Spirv::Id> Translator::MembersOf(LLVMValueRef aggregate) {
    const LLVMTypeRef type = LLVMTypeOf(aggregate);
    if (LLVMGetTypeKind(type) != LLVMStructTypeKind) {
        Bad("an array used as one value");
        return {};
    }
    const unsigned count = LLVMCountStructElementTypes(type);
    std::vector<Id> members;
    if (LLVMIsAInsertValueInst(aggregate) != nullptr && LLVMGetNumIndices(aggregate) == 1) {
        members = MembersOf(LLVMGetOperand(aggregate, 0));
        const unsigned index = LLVMGetIndices(aggregate)[0];
        if (index < members.size()) members[index] = Use(LLVMGetOperand(aggregate, 1));
    } else if (LLVMIsAConstant(aggregate) != nullptr) {
        for (unsigned i = 0; i < count; ++i) {
            const LLVMValueRef element = LLVMGetAggregateElement(aggregate, i);
            members.push_back(element == nullptr ? Bad("a struct constant without members") : ConstantOf(element));
        }
    } else {
        Bad("a struct that is not built member by member");
    }
    return members;
}

LLVMValueRef Translator::ObjectOf(LLVMValueRef pointer) {
    std::set<LLVMValueRef> seen;
    // Walks to what the pointer was derived from; a phi may lead back to itself.
    const auto walk = [&](auto& self, LLVMValueRef value) -> LLVMValueRef {
        if (!seen.insert(value).second) return nullptr;
        if (IsGep(value) || IsPointerCast(value)) return self(self, LLVMGetOperand(value, 0));
        if (LLVMIsASelectInst(value) != nullptr) return self(self, LLVMGetOperand(value, 1));
        if (LLVMIsAPHINode(value) != nullptr) {
            for (unsigned i = 0; i < LLVMCountIncoming(value); ++i) {
                if (const LLVMValueRef object = self(self, LLVMGetIncomingValue(value, i))) return object;
            }
            return nullptr;
        }
        const bool object = LLVMIsAArgument(value) != nullptr || LLVMIsAAllocaInst(value) != nullptr ||
                            LLVMIsAGlobalVariable(value) != nullptr;
        return object ? value : nullptr;
    };
    return walk(walk, pointer);
}

const Translator::Region& Translator::RegionOf(LLVMValueRef object) {
    static const Region kNone;
    if (object == nullptr) {
        Bad("a pointer into memory that cannot be told");
        return kNone;
    }
    const auto found = regions_.find(object);
    if (found != regions_.end()) return found->second;

    Region region;
    std::uint64_t bytes = 0;
    LLVMValueRef initial = nullptr;
    if (LLVMIsAAllocaInst(object) != nullptr) {
        const LLVMValueRef count = LLVMGetOperand(object, 0);
        if (LLVMIsAConstantInt(count) == nullptr) {
            Bad("a stack array of unknown length");
            return kNone;
        }
        bytes = LLVMABISizeOfType(layout_, LLVMGetAllocatedType(object)) * LLVMConstIntGetZExtValue(count);
    } else if (LLVMIsAGlobalVariable(object) != nullptr) {
        initial = LLVMGetInitializer(object);
        if (initial != nullptr && LLVMIsUndef(initial) != 0) initial = nullptr;
        // Address space 3 is Metal's threadgroup memory.
        const bool shared = LLVMGetPointerAddressSpace(LLVMTypeOf(object)) == 3;
        region.storage = shared ? spv::StorageClass::Workgroup : spv::StorageClass::Private;
        bytes = LLVMABISizeOfType(layout_, LLVMGlobalGetValueType(object));
    } else {
        Bad("a pointer argument that is not a buffer");
        return kNone;
    }
    const Id array = spirv_.WordArray(static_cast<std::uint32_t>((bytes + 3) / 4));
    if (region.storage == spv::StorageClass::Function) {
        region.variable = spirv_.Local(array);
    } else {
        Id contents = 0;
        if (initial != nullptr) {
            std::vector<std::uint32_t> words((bytes + 3) / 4, 0);
            FlattenConstant(initial, 0, words);
            for (std::uint32_t& word : words) word = spirv_.ConstantUint(word);
            contents = spirv_.Constant(array, spv::Op::OpConstantComposite, words);
        }
        region.variable = spirv_.Variable(spirv_.Pointer(region.storage, array), region.storage, contents);
        interface_.push_back(region.variable);
    }
    return regions_[object] = region;
}

// A constant's bytes as memory holds them, into `words` from byte `offset`.
void Translator::FlattenConstant(LLVMValueRef constant, std::uint64_t offset, std::vector<std::uint32_t>& words) {
    const LLVMTypeRef type = LLVMTypeOf(constant);
    const auto each = [&](unsigned count, auto offset_of) {
        for (unsigned i = 0; i < count; ++i) {
            const LLVMValueRef element = LLVMGetAggregateElement(constant, i);
            if (element == nullptr) return static_cast<void>(Bad("a constant table without elements"));
            FlattenConstant(element, offset + offset_of(i), words);
        }
    };
    switch (LLVMGetTypeKind(type)) {
    case LLVMArrayTypeKind:
    case LLVMVectorTypeKind: {
        const std::uint64_t stride = LLVMABISizeOfType(layout_, LLVMGetElementType(type));
        const unsigned count = LLVMGetTypeKind(type) == LLVMArrayTypeKind
                                   ? static_cast<unsigned>(LLVMGetArrayLength2(type))
                                   : LLVMGetVectorSize(type);
        return each(count, [&](unsigned i) { return i * stride; });
    }
    case LLVMStructTypeKind:
        return each(LLVMCountStructElementTypes(type),
                    [&](unsigned i) { return LLVMOffsetOfElement(layout_, type, i); });
    default: break;
    }
    if (LLVMIsUndef(constant) != 0 || LLVMIsNull(constant) != 0) return;
    std::uint32_t bits = 0;
    if (LLVMIsAConstantInt(constant) != nullptr && LLVMGetIntTypeWidth(type) == 32) {
        bits = static_cast<std::uint32_t>(LLVMConstIntGetZExtValue(constant));
    } else if (LLVMIsAConstantFP(constant) != nullptr && LLVMGetTypeKind(type) == LLVMFloatTypeKind) {
        LLVMBool inexact = 0;
        bits = std::bit_cast<std::uint32_t>(static_cast<float>(LLVMConstRealGetDouble(constant, &inexact)));
    } else {
        return static_cast<void>(Bad("a constant table of something other than 32-bit numbers"));
    }
    if (offset % 4 != 0 || offset / 4 >= words.size()) return static_cast<void>(Bad("a misplaced constant"));
    words[offset / 4] = bits;
}

Translator::Pointer Translator::PointerOf(LLVMValueRef value) {
    const auto cached = block_pointers_.find(value);
    if (cached != block_pointers_.end()) return cached->second;
    Pointer pointer;
    if (IsGep(value)) {
        pointer = PointerOf(LLVMGetOperand(value, 0));
        LLVMTypeRef type = LLVMGetGEPSourceElementType(value);
        const auto add = [&](LLVMValueRef index, std::uint64_t stride) {
            if (LLVMIsAConstantInt(index) != nullptr) {
                pointer.constant +=
                    static_cast<std::uint32_t>(static_cast<std::uint64_t>(LLVMConstIntGetSExtValue(index)) * stride);
                return;
            }
            Id term = Use(index);
            const auto factor = static_cast<std::uint32_t>(stride & (~stride + 1));
            pointer.multiple = pointer.dynamic == 0 ? factor : std::min(pointer.multiple, factor);
            if (stride != 1) {
                const Id scale = spirv_.ConstantUint(static_cast<std::uint32_t>(stride));
                term = spirv_.Value(spv::Op::OpIMul, spirv_.Uint(), {term, scale});
            }
            pointer.dynamic =
                pointer.dynamic == 0 ? term : spirv_.Value(spv::Op::OpIAdd, spirv_.Uint(), {pointer.dynamic, term});
        };
        const unsigned operands = static_cast<unsigned>(LLVMGetNumOperands(value));
        for (unsigned i = 1; i < operands; ++i) {
            const LLVMValueRef index = LLVMGetOperand(value, i);
            if (i == 1) {
                add(index, LLVMABISizeOfType(layout_, type));
            } else if (LLVMGetTypeKind(type) == LLVMStructTypeKind) {
                if (LLVMIsAConstantInt(index) == nullptr) return Bad("a struct member chosen at run time"), Pointer{};
                const unsigned member = static_cast<unsigned>(LLVMConstIntGetZExtValue(index));
                pointer.constant += static_cast<std::uint32_t>(LLVMOffsetOfElement(layout_, type, member));
                type = LLVMStructGetTypeAtIndex(type, member);
            } else if (LLVMGetTypeKind(type) == LLVMArrayTypeKind || LLVMGetTypeKind(type) == LLVMVectorTypeKind) {
                type = LLVMGetElementType(type);
                add(index, LLVMABISizeOfType(layout_, type));
            } else {
                return Bad("an address computed inside a scalar"), Pointer{};
            }
        }
    } else if (IsPointerCast(value)) {
        pointer = PointerOf(LLVMGetOperand(value, 0));
    } else if (LLVMIsASelectInst(value) != nullptr) {
        const Pointer a = PointerOf(LLVMGetOperand(value, 1));
        const Pointer b = PointerOf(LLVMGetOperand(value, 2));
        if (a.object != b.object) return Bad("a pointer chosen between two memories"), Pointer{};
        pointer.object = a.object;
        pointer.dynamic =
            spirv_.Value(spv::Op::OpSelect, spirv_.Uint(), {Use(LLVMGetOperand(value, 0)), OffsetOf(a), OffsetOf(b)});
    } else if (LLVMIsAPHINode(value) != nullptr) {
        pointer.object = ObjectOf(value);
        pointer.dynamic = Use(value);
    } else {
        pointer.object = ObjectOf(value);
        if (pointer.object != value) return Bad("a pointer that is not derived from memory"), Pointer{};
    }
    block_pointers_[value] = pointer;
    return pointer;
}

Spirv::Id Translator::OffsetOf(const Pointer& pointer) {
    const Id constant = spirv_.ConstantUint(pointer.constant);
    if (pointer.dynamic == 0) return constant;
    if (pointer.constant == 0) return pointer.dynamic;
    return spirv_.Value(spv::Op::OpIAdd, spirv_.Uint(), {pointer.dynamic, constant});
}

Spirv::Id Translator::RowAt(const Region& region, const Pointer& at) {
    Id row = spirv_.ConstantUint(at.constant / 16);
    if (at.dynamic != 0 && at.multiple % 16 == 0) {
        // Apart, so the GPU can take the constant as the read's own offset.
        const Id moved =
            spirv_.Value(spv::Op::OpShiftRightLogical, spirv_.Uint(), {at.dynamic, spirv_.ConstantUint(4)});
        row = at.constant < 16 ? moved : spirv_.Value(spv::Op::OpIAdd, spirv_.Uint(), {moved, row});
    } else if (at.dynamic != 0) {
        row = spirv_.Value(spv::Op::OpShiftRightLogical, spirv_.Uint(), {OffsetOf(at), spirv_.ConstantUint(4)});
    }
    const Id type = spirv_.Pointer(region.storage, spirv_.Vector(spirv_.Uint(), 4));
    return spirv_.Value(spv::Op::OpAccessChain, type, {region.variable, spirv_.ConstantUint(0), row});
}

Spirv::Id Translator::WordAt(const Pointer& pointer, std::uint32_t offset) {
    const Region& region = RegionOf(pointer.object);
    Pointer at = pointer;
    at.constant += offset;
    if (region.storage == spv::StorageClass::Uniform) {
        const bool fixed = at.dynamic == 0 || at.multiple % 16 == 0;
        if (fixed && at.constant % 4 != 0) return Bad("memory read at an address that is not a multiple of 4");
        Id column = spirv_.ConstantUint(at.constant % 16 / 4);
        if (!fixed) {
            column = spirv_.Value(spv::Op::OpShiftRightLogical, spirv_.Uint(), {OffsetOf(at), spirv_.ConstantUint(2)});
            column = spirv_.Value(spv::Op::OpBitwiseAnd, spirv_.Uint(), {column, spirv_.ConstantUint(3)});
        }
        const Id row = RowAt(region, at);
        return spirv_.Value(spv::Op::OpAccessChain, spirv_.Pointer(region.storage, spirv_.Uint()), {row, column});
    }
    if (region.base != 0) {
        at.dynamic =
            at.dynamic == 0 ? region.base : spirv_.Value(spv::Op::OpIAdd, spirv_.Uint(), {at.dynamic, region.base});
    }
    Id index = 0;
    if (at.dynamic == 0) {
        if (at.constant % 4 != 0) return Bad("memory read at an address that is not a multiple of 4");
        index = spirv_.ConstantUint(at.constant / 4);
    } else {
        index = spirv_.Value(spv::Op::OpShiftRightLogical, spirv_.Uint(), {OffsetOf(at), spirv_.ConstantUint(2)});
    }
    const Id word = spirv_.Pointer(region.storage, spirv_.Uint());
    // A buffer's words are the one member of its block.
    if (region.storage == spv::StorageClass::StorageBuffer) {
        return spirv_.Value(spv::Op::OpAccessChain, word, {region.variable, spirv_.ConstantUint(0), index});
    }
    return spirv_.Value(spv::Op::OpAccessChain, word, {region.variable, index});
}

Spirv::Id Translator::Load(LLVMTypeRef type, const Pointer& pointer, std::uint32_t offset) {
    const Shape shape = ShapeOf(type);
    if (shape.count > 1) {
        const LLVMTypeRef element = LLVMGetElementType(type);
        const std::uint32_t size = static_cast<std::uint32_t>(LLVMABISizeOfType(layout_, element));
        const Region& region = RegionOf(pointer.object);
        const bool fixed = pointer.dynamic == 0 || pointer.multiple % 16 == 0;
        Pointer at = pointer;
        at.constant += offset;
        const std::uint32_t first = at.constant % 16 / 4;
        if (region.storage == spv::StorageClass::Uniform && ShapeOf(element).IsWord() && fixed &&
            at.constant % 4 == 0 && first + shape.count <= 4) {
            Id row = spirv_.Value(spv::Op::OpLoad, spirv_.Vector(spirv_.Uint(), 4), {RowAt(region, at)});
            if (shape.count < 4) {
                std::vector<std::uint32_t> words{row, row};
                for (std::uint32_t i = 0; i < shape.count; ++i) words.push_back(first + i);
                row = spirv_.Value(spv::Op::OpVectorShuffle, spirv_.Vector(spirv_.Uint(), shape.count), words);
            }
            return shape.kind == Shape::Kind::kInt ? row : spirv_.Value(spv::Op::OpBitcast, TypeOf(shape), {row});
        }
        std::vector<std::uint32_t> parts;
        for (std::uint32_t i = 0; i < shape.count; ++i) parts.push_back(Load(element, pointer, offset + i * size));
        return spirv_.Value(spv::Op::OpCompositeConstruct, TypeOf(shape), parts);
    }
    if (!shape.IsWord()) return Bad("a load of something other than 32-bit numbers");
    const Id bits = spirv_.Value(spv::Op::OpLoad, spirv_.Uint(), {WordAt(pointer, offset)});
    if (shape.kind == Shape::Kind::kInt) return bits;
    return spirv_.Value(spv::Op::OpBitcast, spirv_.Float(), {bits});
}

void Translator::Store(LLVMTypeRef type, Id value, const Pointer& pointer, std::uint32_t offset) {
    const Shape shape = ShapeOf(type);
    if (shape.count > 1) {
        const LLVMTypeRef element = LLVMGetElementType(type);
        const std::uint32_t size = static_cast<std::uint32_t>(LLVMABISizeOfType(layout_, element));
        for (std::uint32_t i = 0; i < shape.count; ++i) {
            const Id part = spirv_.Value(spv::Op::OpCompositeExtract, TypeOf(ShapeOf(element)), {value, i});
            Store(element, part, pointer, offset + i * size);
        }
        return;
    }
    if (!shape.IsWord()) {
        Bad("a store of something other than 32-bit numbers");
        return;
    }
    const Id bits = shape.kind == Shape::Kind::kInt ? value : spirv_.Value(spv::Op::OpBitcast, spirv_.Uint(), {value});
    spirv_.Emit(spv::Op::OpStore, {WordAt(pointer, offset), bits});
}

}  // namespace nightcap::air
