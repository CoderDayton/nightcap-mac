// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "spirv.h"

#include <bit>
#include <cstring>

namespace nightcap::air {
namespace {

// A string as SPIR-V words: UTF-8, null-terminated, padded to a word.
std::vector<std::uint32_t> Text(std::string_view text) {
    std::vector<std::uint32_t> words(text.size() / 4 + 1, 0);
    std::memcpy(words.data(), text.data(), text.size());
    return words;
}

std::uint32_t Word(auto value) { return static_cast<std::uint32_t>(value); }

std::vector<std::uint32_t> Join(std::initializer_list<std::uint32_t> head, std::span<const std::uint32_t> tail) {
    std::vector<std::uint32_t> all(head);
    all.insert(all.end(), tail.begin(), tail.end());
    return all;
}
std::vector<std::uint32_t> Join(std::initializer_list<std::uint32_t> head, std::initializer_list<std::uint32_t> tail) {
    return Join(head, std::span(tail.begin(), tail.size()));
}

}  // namespace

void Spirv::Append(Section& section, spv::Op op, std::span<const std::uint32_t> operands) {
    section.push_back(Word(operands.size() + 1) << 16 | Word(op));
    section.insert(section.end(), operands.begin(), operands.end());
}

void Spirv::Capability(spv::Capability capability) {
    const std::vector<std::uint32_t> key{Word(spv::Op::OpCapability), Word(capability)};
    if (declared_.emplace(key, 0).second) Append(capabilities_, spv::Op::OpCapability, {Word(capability)});
}

void Spirv::EntryPoint(spv::ExecutionModel model, Id function, std::string_view name, std::span<const Id> interface) {
    std::vector<std::uint32_t> operands{Word(model), function};
    const std::vector<std::uint32_t> text = Text(name);
    operands.insert(operands.end(), text.begin(), text.end());
    operands.insert(operands.end(), interface.begin(), interface.end());
    Append(entry_points_, spv::Op::OpEntryPoint, operands);
}

void Spirv::ExecutionMode(Id function, spv::ExecutionMode mode, Words operands) {
    const bool ids = mode == spv::ExecutionMode::LocalSizeId;
    Append(modes_, ids ? spv::Op::OpExecutionModeId : spv::Op::OpExecutionMode, Join({function, Word(mode)}, operands));
}

void Spirv::Decorate(Id target, spv::Decoration decoration, Words operands) {
    Append(decorations_, spv::Op::OpDecorate, Join({target, Word(decoration)}, operands));
}

void Spirv::MemberDecorate(Id type, std::uint32_t member, spv::Decoration decoration, Words operands) {
    Append(decorations_, spv::Op::OpMemberDecorate, Join({type, member, Word(decoration)}, operands));
}

std::pair<Spirv::Id, bool> Spirv::Intern(std::vector<std::uint32_t> key) {
    const auto [entry, added] = declared_.emplace(std::move(key), 0);
    if (added) entry->second = NewId();
    return {entry->second, added};
}

Spirv::Id Spirv::Type(spv::Op op, std::span<const std::uint32_t> operands) {
    const auto [id, added] = Intern(Join({Word(op)}, operands));
    if (added) Append(globals_, op, Join({id}, operands));
    return id;
}

Spirv::Id Spirv::Vector(Id component, std::uint32_t count) {
    return count == 1 ? component : Type(spv::Op::OpTypeVector, {component, count});
}

Spirv::Id Spirv::Pointer(spv::StorageClass storage, Id type) {
    return Type(spv::Op::OpTypePointer, {Word(storage), type});
}

Spirv::Id Spirv::WordArray(std::uint32_t count) {
    if (count != 0) return Type(spv::Op::OpTypeArray, {Uint(), ConstantUint(count)});
    // Only memory with a layout, a buffer's, may say how far apart its words are.
    const std::size_t before = declared_.size();
    const Id array = Type(spv::Op::OpTypeRuntimeArray, {Uint()});
    if (declared_.size() != before) Decorate(array, spv::Decoration::ArrayStride, {4});
    return array;
}

Spirv::Id Spirv::RowArray(std::uint32_t count) {
    const Id length = ConstantUint(count);
    const Id row = Vector(Uint(), 4);
    const std::size_t before = declared_.size();
    const Id array = Type(spv::Op::OpTypeArray, {row, length});
    if (declared_.size() != before) Decorate(array, spv::Decoration::ArrayStride, {16});
    return array;
}

Spirv::Id Spirv::Constant(Id type, spv::Op op, std::span<const std::uint32_t> operands) {
    const auto [id, added] = Intern(Join({Word(op), type}, operands));
    if (added) Append(globals_, op, Join({type, id}, operands));
    return id;
}

Spirv::Id Spirv::ConstantFloat(float value) {
    return Constant(Float(), spv::Op::OpConstant, {std::bit_cast<std::uint32_t>(value)});
}

Spirv::Id Spirv::Splat(Id vector_type, Id scalar, std::uint32_t count) {
    if (count == 1) return scalar;
    const std::vector<std::uint32_t> parts(count, scalar);
    return Constant(vector_type, spv::Op::OpConstantComposite, parts);
}

Spirv::Id Spirv::SpecConstant(std::uint32_t spec_id, std::uint32_t value) {
    const Id type = Uint();
    const Id id = NewId();
    Append(globals_, spv::Op::OpSpecConstant, {type, id, value});
    Decorate(id, spv::Decoration::SpecId, {spec_id});
    return id;
}

Spirv::Id Spirv::Variable(Id pointer_type, spv::StorageClass storage, Id contents) {
    const Id id = NewId();
    if (contents == 0) {
        Append(globals_, spv::Op::OpVariable, {pointer_type, id, Word(storage)});
    } else {
        Append(globals_, spv::Op::OpVariable, {pointer_type, id, Word(storage), contents});
    }
    return id;
}

Spirv::Id Spirv::Local(Id type) {
    const Id id = NewId();
    Append(locals_, spv::Op::OpVariable,
           {Pointer(spv::StorageClass::Function, type), id, Word(spv::StorageClass::Function)});
    return id;
}

void Spirv::BeginFunction(Id function, Id result_type, Id function_type) {
    Append(header_, spv::Op::OpFunction, {result_type, function, 0, function_type});
}

void Spirv::EndFunction() {
    // The first block's label, which is the first thing in the body, goes
    // before the variables.
    const std::size_t label = body_.empty() ? 0 : body_[0] >> 16;
    functions_.insert(functions_.end(), header_.begin(), header_.end());
    functions_.insert(functions_.end(), body_.begin(), body_.begin() + static_cast<std::ptrdiff_t>(label));
    functions_.insert(functions_.end(), locals_.begin(), locals_.end());
    functions_.insert(functions_.end(), body_.begin() + static_cast<std::ptrdiff_t>(label), body_.end());
    Append(functions_, spv::Op::OpFunctionEnd, {});
    header_.clear();
    locals_.clear();
    body_.clear();
}

void Spirv::Emit(spv::Op op, std::span<const std::uint32_t> operands) {
    Append(op == spv::Op::OpFunctionParameter ? header_ : body_, op, operands);
}

Spirv::Id Spirv::Value(spv::Op op, Id type, std::span<const std::uint32_t> operands) {
    const Id id = NewId();
    Emit(op, Join({type, id}, operands));
    return id;
}

Spirv::Id Spirv::Extended(GLSLstd450 instruction, Id type, Words operands) {
    if (glsl_ == 0) glsl_ = NewId();
    return Value(spv::Op::OpExtInst, type, Join({glsl_, Word(instruction)}, operands));
}

Spirv::Id Spirv::Label() {
    const Id label = NewId();
    Label(label);
    return label;
}

std::vector<std::uint32_t> Spirv::Finish() {
    // Magic, version 1.6, generator 0, id bound, schema.
    std::vector<std::uint32_t> out{spv::MagicNumber, 0x00010600, 0, next_id_, 0};
    out.insert(out.end(), capabilities_.begin(), capabilities_.end());
    if (glsl_ != 0) {
        std::vector<std::uint32_t> import{glsl_};
        const std::vector<std::uint32_t> name = Text("GLSL.std.450");
        import.insert(import.end(), name.begin(), name.end());
        Append(out, spv::Op::OpExtInstImport, import);
    }
    Append(out, spv::Op::OpMemoryModel, {Word(spv::AddressingModel::Logical), Word(spv::MemoryModel::GLSL450)});
    for (const Section* section : {&entry_points_, &modes_, &decorations_, &globals_, &functions_}) {
        out.insert(out.end(), section->begin(), section->end());
    }
    return out;
}

}  // namespace nightcap::air
