// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_AIR_TRANSLATOR_H_
#define NIGHTCAP_SRC_AIR_TRANSLATOR_H_

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "flow.h"
#include "llvm.h"
#include "module.h"
#include "spirv.h"

namespace nightcap::air {

// One AIR entry point, and the functions it calls, as a SPIR-V module.
//
// Integers of every width are 32-bit unsigned words in SPIR-V: AIR uses
// 64-bit ones only to index memory, and narrower results are masked. Memory
// (buffers, stack arrays, threadgroup arrays) is arrays of words addressed
// by byte offset, so a load does not depend on the type a pointer was
// derived with.
class Translator {
public:
    Translator(const Module& module, const Module::Entry& entry);
    Result<std::vector<std::uint32_t>> Run();

private:
    using Id = Spirv::Id;

    struct Shape {
        enum class Kind { kVoid, kBool, kInt, kFloat, kHalf, kPointer, kAggregate };
        Kind kind = Kind::kVoid;
        std::uint32_t count = 1;
        std::uint32_t bits = 32;
        // What memory holds as one word, which Load and Store move.
        bool IsWord() const { return kind == Kind::kFloat || (kind == Kind::kInt && bits == 32); }
    };

    struct Region {
        Id variable = 0;
        spv::StorageClass storage = spv::StorageClass::Function;
        // A buffer's bound byte offset, read when the entry point starts.
        Id base = 0;
    };
    struct Resource {
        Id variable = 0;
        Id type = 0;
        const Argument* argument = nullptr;
    };
    struct Pointer {
        // The argument, alloca or global pointed into; null when unknown.
        LLVMValueRef object = nullptr;
        // Byte offset: `dynamic`, when not 0, plus `constant`.
        Id dynamic = 0;
        std::uint32_t constant = 0;
        // A power of two that divides `dynamic`.
        std::uint32_t multiple = 1;
    };
    // A block of the function, or one test of a switch.
    struct Node {
        LLVMBasicBlockRef block = nullptr;
        // For a switch test after the first: the case tested.
        unsigned switch_case = 0;
    };
    struct Scope {
        Id merge = 0;
        Id next = 0;
    };
    // An input or output variable, and the SPIR-V type it was declared with.
    struct Interface {
        LLVMValueRef parameter = nullptr;
        Id variable = 0;
        Id type = 0;
    };

    // Records the first failure. What is written after one is discarded.
    Id Bad(std::string message);

    void DeclareInterface();
    void DeclareArgument(const Argument& argument, LLVMValueRef parameter);
    void DeclareOutput(const Output& output, LLVMTypeRef type);
    Id DeclareVariable(spv::StorageClass storage, Id type);
    Id InterfaceType(std::string_view type_name, LLVMTypeRef type);
    void TranslateFunction(LLVMValueRef function, bool entry);
    FlowGraph BuildGraph(LLVMValueRef function);
    void EmitSequence(const std::vector<Flow>& code);
    void EmitNode(const Node& node, int index);
    void EmitEdge(int from, std::size_t way);
    void EmitReturn(LLVMValueRef instruction);
    void EnsureOpen();
    // Starts on `block`'s instructions: what the last block derived is gone.
    void EnterBlock(LLVMBasicBlockRef block);
    // Whether a switch's value is the case that sends it to successor `way`.
    Id SwitchTest(LLVMValueRef last, unsigned way);

    Shape ShapeOf(LLVMTypeRef type);
    Id TypeOf(const Shape& shape);
    Id TypeOf(LLVMTypeRef type) { return TypeOf(ShapeOf(type)); }
    Id Use(LLVMValueRef value);
    Id ConstantOf(LLVMValueRef value);
    void Define(LLVMValueRef instruction, Id id);
    std::vector<Id> MembersOf(LLVMValueRef aggregate);
    Pointer PointerOf(LLVMValueRef value);
    LLVMValueRef ObjectOf(LLVMValueRef pointer);
    const Region& RegionOf(LLVMValueRef object);
    void FlattenConstant(LLVMValueRef constant, std::uint64_t offset, std::vector<std::uint32_t>& words);
    Id OffsetOf(const Pointer& pointer);
    Id WordAt(const Pointer& pointer, std::uint32_t offset);
    // The 16 bytes of a uniform block that `at` is in.
    Id RowAt(const Region& region, const Pointer& at);
    Id Load(LLVMTypeRef type, const Pointer& pointer, std::uint32_t offset);
    void Store(LLVMTypeRef type, Id value, const Pointer& pointer, std::uint32_t offset);
    // `value` kept to `bits`, as a narrower integer type's arithmetic would.
    Id Narrow(Id value, const Shape& shape);
    Id SignExtend(Id value, const Shape& shape);
    Id Splat(const Shape& shape, Id scalar_constant);

    void Instruction(LLVMValueRef instruction);
    Id Binary(LLVMValueRef instruction);
    Id Compare(LLVMValueRef instruction);
    Id Cast(LLVMValueRef instruction);
    Id Shuffle(LLVMValueRef instruction);
    void Memory(LLVMValueRef call, std::string_view name);

    Id Call(LLVMValueRef call);
    Id Math(LLVMValueRef call, std::string_view name);
    Id Convert(LLVMValueRef call, std::string_view name);
    Id Texture(LLVMValueRef call, std::string_view name);
    Id ImageOf(LLVMValueRef texture, const Resource** resource);
    Id TexelType(Scalar texel);

    const Module& module_;
    const Module::Entry& entry_;
    LLVMTargetDataRef layout_ = nullptr;
    Spirv spirv_;
    std::string error_;

    std::vector<Id> interface_;
    Id buffer_block_ = 0;
    // By size in bytes.
    std::map<std::uint32_t, Id> uniform_blocks_;
    std::vector<LLVMValueRef> buffers_;
    Id buffer_offsets_ = 0;
    LLVMValueRef position_ = nullptr;
    // A push constant after the buffer offsets: 0 the scaled-texture mask, 1 their scale, 2 the position's.
    Id PushMember(Id type, std::uint32_t after_buffers);
    // Made over asked for a texture slot flagged as scaled, else 1.
    Id TextureScale(std::uint32_t slot);
    std::vector<Interface> outputs_;
    Id default_point_size_ = 0;
    std::vector<Interface> loaded_inputs_;
    std::unordered_map<LLVMValueRef, Id> inputs_;
    std::unordered_map<LLVMValueRef, Region> regions_;
    std::unordered_map<LLVMValueRef, Resource> resources_;
    std::unordered_map<LLVMValueRef, Id> functions_;

    bool is_entry_ = false;
    std::vector<Node> nodes_;
    FlowGraph graph_;
    std::unordered_map<LLVMBasicBlockRef, int> node_of_;
    // Whether values cross blocks through variables: see TranslateFunction.
    bool spill_ = false;
    std::unordered_map<LLVMValueRef, Id> spilled_;
    std::unordered_map<LLVMValueRef, Id> phis_;
    std::unordered_map<LLVMValueRef, Id> values_;
    // Values derived in the current block; forgotten at the next.
    std::unordered_map<LLVMValueRef, Id> block_values_;
    std::unordered_map<LLVMValueRef, Pointer> block_pointers_;
    LLVMBasicBlockRef block_ = nullptr;
    std::map<int, Id> conditions_;
    std::vector<Scope> scopes_;
    Id route_ = 0;
    bool open_ = false;
};

}

#endif
