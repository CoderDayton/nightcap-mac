// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_AIR_SPIRV_H_
#define NIGHTCAP_SRC_AIR_SPIRV_H_

#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp11>

#include <cstdint>
#include <initializer_list>
#include <map>
#include <span>
#include <utility>
#include <string_view>
#include <vector>

namespace nightcap::air {

// Writes one SPIR-V 1.6 module with one entry point. Types and constants
// are declared once however often they are asked for.
class Spirv {
public:
    using Id = std::uint32_t;
    using Words = std::initializer_list<std::uint32_t>;

    Id NewId() { return next_id_++; }

    void Capability(spv::Capability capability);
    void EntryPoint(spv::ExecutionModel model, Id function, std::string_view name, std::span<const Id> interface);
    void ExecutionMode(Id function, spv::ExecutionMode mode, Words operands = {});
    void Decorate(Id target, spv::Decoration decoration, Words operands = {});
    void MemberDecorate(Id type, std::uint32_t member, spv::Decoration decoration, Words operands = {});

    Id Type(spv::Op op, std::span<const std::uint32_t> operands);
    Id Type(spv::Op op, Words operands = {}) { return Type(op, std::span(operands.begin(), operands.size())); }
    Id Void() { return Type(spv::Op::OpTypeVoid); }
    Id Bool() { return Type(spv::Op::OpTypeBool); }
    Id Uint() { return Type(spv::Op::OpTypeInt, {32, 0}); }
    Id Int() { return Type(spv::Op::OpTypeInt, {32, 1}); }
    Id Float() { return Type(spv::Op::OpTypeFloat, {32}); }
    Id Vector(Id component, std::uint32_t count);
    Id Pointer(spv::StorageClass storage, Id type);
    // An array of 32-bit words `count` long, or a buffer's runtime array when 0.
    Id WordArray(std::uint32_t count);
    // A uniform block's array of `count` rows of four words.
    Id RowArray(std::uint32_t count);

    Id Constant(Id type, spv::Op op, std::span<const std::uint32_t> operands);
    Id Constant(Id type, spv::Op op, Words operands = {}) {
        return Constant(type, op, std::span(operands.begin(), operands.size()));
    }
    Id ConstantUint(std::uint32_t value) { return Constant(Uint(), spv::Op::OpConstant, {value}); }
    Id ConstantInt(std::int32_t value) {
        return Constant(Int(), spv::Op::OpConstant, {static_cast<std::uint32_t>(value)});
    }
    Id ConstantFloat(float value);
    Id ConstantBool(bool value) { return Constant(Bool(), value ? spv::Op::OpConstantTrue : spv::Op::OpConstantFalse); }
    // `scalar` repeated `count` times; `scalar` itself when `count` is 1.
    Id Splat(Id vector_type, Id scalar, std::uint32_t count);

    // A 32-bit unsigned constant a pipeline can set, `value` unless it does.
    Id SpecConstant(std::uint32_t spec_id, std::uint32_t value);

    // `contents`, when not 0, is the constant the variable starts as.
    Id Variable(Id pointer_type, spv::StorageClass storage, Id contents = 0);
    // A variable of the function being written. SPIR-V wants them all at the
    // start of its first block, wherever they are asked for.
    Id Local(Id type);

    void BeginFunction(Id function, Id result_type, Id function_type);
    void EndFunction();
    void Emit(spv::Op op, std::span<const std::uint32_t> operands);
    void Emit(spv::Op op, Words operands = {}) { Emit(op, std::span(operands.begin(), operands.size())); }
    Id Value(spv::Op op, Id type, std::span<const std::uint32_t> operands);
    Id Value(spv::Op op, Id type, Words operands) {
        return Value(op, type, std::span(operands.begin(), operands.size()));
    }
    Id Extended(GLSLstd450 instruction, Id type, Words operands);
    Id Label();
    void Label(Id label) { Emit(spv::Op::OpLabel, {label}); }

    std::vector<std::uint32_t> Finish();

private:
    using Section = std::vector<std::uint32_t>;
    static void Append(Section& section, spv::Op op, std::span<const std::uint32_t> operands);
    static void Append(Section& section, spv::Op op, Words operands) {
        Append(section, op, std::span(operands.begin(), operands.size()));
    }
    // The id declared for `key`, made now when `added`.
    std::pair<Id, bool> Intern(std::vector<std::uint32_t> key);

    Id next_id_ = 1;
    Id glsl_ = 0;
    Section capabilities_, entry_points_, modes_, decorations_, globals_, functions_;
    Section header_, locals_, body_;
    std::map<std::vector<std::uint32_t>, Id> declared_;
};

}

#endif
