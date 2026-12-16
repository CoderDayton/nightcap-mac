// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "module.h"

#include <array>
#include <charconv>
#include <optional>
#include <utility>
#include <vector>

namespace nightcap::air {
namespace {

void Diagnose(LLVMDiagnosticInfoRef info, void* into) {
    char* text = LLVMGetDiagInfoDescription(info);
    auto& out = *static_cast<std::string*>(into);
    if (!out.empty()) out += "; ";
    out += text;
    LLVMDisposeMessage(text);
}

std::vector<LLVMValueRef> Operands(LLVMValueRef node) {
    std::vector<LLVMValueRef> out(node == nullptr ? 0 : LLVMGetMDNodeNumOperands(node));
    if (!out.empty()) LLVMGetMDNodeOperands(node, out.data());
    return out;
}

std::optional<std::string_view> Text(LLVMValueRef value) {
    unsigned length = 0;
    const char* text = value == nullptr ? nullptr : LLVMGetMDString(value, &length);
    if (text == nullptr) return std::nullopt;
    return std::string_view(text, length);
}

std::optional<std::uint32_t> Number(LLVMValueRef value) {
    if (value == nullptr || LLVMIsAConstantInt(value) == nullptr) return std::nullopt;
    return static_cast<std::uint32_t>(LLVMConstIntGetZExtValue(value));
}

std::optional<std::uint32_t> UserLocation(std::string_view text) {
    constexpr std::string_view prefix = "user(locn";
    if (!text.starts_with(prefix) || !text.ends_with(")")) return std::nullopt;
    text = text.substr(prefix.size(), text.size() - prefix.size() - 1);
    std::uint32_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc() || parsed.ptr != text.data() + text.size()) return std::nullopt;
    return value;
}

// "texture2d_array<float, sample>" into the argument's shape and texel type.
bool ReadTextureType(std::string_view type, Argument& argument) {
    constexpr std::array<std::pair<std::string_view, TextureShape>, 5> shapes{{
        {"texture2d_array<", TextureShape::k2DArray},
        {"texture2d_ms<", TextureShape::k2DMultisample},
        {"texture2d<", TextureShape::k2D},
        {"texture3d<", TextureShape::k3D},
        {"texturecube<", TextureShape::kCube},
    }};
    constexpr std::array<std::pair<std::string_view, Scalar>, 3> texels{{
        {"float,", Scalar::kFloat},
        {"int,", Scalar::kInt},
        {"uint,", Scalar::kUint},
    }};
    for (const auto& [prefix, shape] : shapes) {
        if (!type.starts_with(prefix)) continue;
        argument.shape = shape;
        type.remove_prefix(prefix.size());
        for (const auto& [name, texel] : texels) {
            if (!type.starts_with(name)) continue;
            argument.texel = texel;
            return true;
        }
    }
    return false;
}

// The fields every argument and output ends with.
template <typename T>
void ReadNames(const std::vector<LLVMValueRef>& fields, T& into) {
    for (std::size_t i = 0; i + 1 < fields.size(); ++i) {
        const auto key = Text(fields[i]);
        const auto value = Text(fields[i + 1]);
        if (key == "air.arg_type_name" && value) into.type_name = *value;
        if (key == "air.arg_name" && value) into.name = *value;
    }
}

Result<Argument> ReadArgument(LLVMValueRef node) {
    const std::vector<LLVMValueRef> fields = Operands(node);
    const auto kind = fields.size() < 2 ? std::nullopt : Text(fields[1]);
    if (!kind) return fail("an AIR argument has no kind");
    Argument argument;
    ReadNames(fields, argument);

    using Kind = Argument::Kind;
    constexpr std::array<std::pair<std::string_view, Kind>, 12> kinds{{
        {"air.vertex_input", Kind::kVertexInput},
        {"air.fragment_input", Kind::kFragmentInput},
        {"air.buffer", Kind::kBuffer},
        {"air.texture", Kind::kTexture},
        {"air.sampler", Kind::kSampler},
        {"air.position", Kind::kPosition},
        {"air.front_facing", Kind::kFrontFacing},
        {"air.instance_id", Kind::kInstanceId},
        {"air.vertex_id", Kind::kVertexId},
        {"air.thread_position_in_grid", Kind::kThreadPositionInGrid},
        {"air.thread_position_in_threadgroup", Kind::kThreadPositionInThreadgroup},
        {"air.thread_index_in_threadgroup", Kind::kThreadIndexInThreadgroup},
    }};
    bool known = false;
    for (const auto& [name, value] : kinds) {
        if (*kind != name) continue;
        argument.kind = value;
        known = true;
    }
    if (!known) return fail("AIR argument kind " + std::string(*kind) + " is not supported");

    bool located = false;
    for (std::size_t i = 2; i < fields.size(); ++i) {
        const auto field = Text(fields[i]);
        if (!field) continue;
        const auto next = i + 1 < fields.size() ? Number(fields[i + 1]) : std::nullopt;
        if (*field == "air.location_index" && next) {
            argument.index = *next;
            located = true;
        } else if (*field == "air.buffer_size" && next) {
            argument.buffer_size = *next;
        } else if (const auto location = UserLocation(*field)) {
            argument.index = *location;
            located = true;
        } else if (*field == "air.centroid") {
            argument.interpolation = Interpolation::kCentroid;
        } else if (*field == "air.no_perspective") {
            argument.interpolation = Interpolation::kNoPerspective;
        } else if (*field == "air.flat") {
            argument.interpolation = Interpolation::kFlat;
        } else if (*field == "air.read") {
            argument.access = Access::kRead;
        } else if (*field == "air.write") {
            argument.access = Access::kWrite;
        } else if (*field == "air.read_write") {
            argument.access = Access::kReadWrite;
        }
    }
    const bool needs_location = argument.kind <= Kind::kSampler;
    if (needs_location && !located) return fail("AIR argument " + argument.name + " has no location");
    if (argument.kind == Kind::kTexture && !ReadTextureType(argument.type_name, argument)) {
        return fail("AIR texture type " + argument.type_name + " is not supported");
    }
    return argument;
}

Result<Output> ReadOutput(LLVMValueRef node) {
    const std::vector<LLVMValueRef> fields = Operands(node);
    const auto kind = fields.empty() ? std::nullopt : Text(fields[0]);
    if (!kind) return fail("an AIR output has no kind");
    Output output;
    ReadNames(fields, output);
    if (*kind == "air.position") {
        output.kind = Output::Kind::kPosition;
    } else if (*kind == "air.point_size") {
        output.kind = Output::Kind::kPointSize;
    } else if (*kind == "air.depth") {
        output.kind = Output::Kind::kDepth;
    } else if (*kind == "air.render_target") {
        const auto target = fields.size() < 2 ? std::nullopt : Number(fields[1]);
        if (!target) return fail("AIR render target " + output.name + " has no index");
        output.kind = Output::Kind::kRenderTarget;
        output.index = *target;
    } else if (*kind == "air.vertex_output") {
        const auto user = fields.size() < 2 ? std::nullopt : Text(fields[1]);
        const auto location = user ? UserLocation(*user) : std::nullopt;
        if (!location) return fail("AIR vertex output " + output.name + " has no location");
        output.index = *location;
    } else {
        return fail("AIR output kind " + std::string(*kind) + " is not supported");
    }
    return output;
}

}  // namespace

Module::Module(Module&& other) noexcept
    : context_(std::exchange(other.context_, nullptr)),
      module_(std::exchange(other.module_, nullptr)),
      diagnostics_(std::exchange(other.diagnostics_, nullptr)) {}

Module::~Module() {
    if (module_ != nullptr) LLVMDisposeModule(module_);
    if (context_ != nullptr) LLVMContextDispose(context_);
    delete diagnostics_;
}

Result<Module> Module::Parse(std::span<const std::byte> bitcode) {
    if (const Result<void> loaded = llvm::Load(); !loaded) return std::unexpected(loaded.error());
    Module module;
    module.diagnostics_ = new std::string();
    module.context_ = LLVMContextCreate();
    LLVMContextSetDiagnosticHandler(module.context_, Diagnose, module.diagnostics_);
    const LLVMMemoryBufferRef buffer =
        LLVMCreateMemoryBufferWithMemoryRange(reinterpret_cast<const char*>(bitcode.data()), bitcode.size(), "air", 0);
    const bool failed = LLVMParseBitcodeInContext2(module.context_, buffer, &module.module_) != 0;
    LLVMDisposeMemoryBuffer(buffer);
    if (failed) {
        module.module_ = nullptr;
        return fail("AIR bitcode is not readable: " + *module.diagnostics_);
    }
    return module;
}

Result<Module::Entry> Module::FindEntry(std::string_view name) const {
    constexpr std::array<std::pair<const char*, Stage>, 3> stages{{
        {"air.vertex", Stage::kVertex},
        {"air.fragment", Stage::kFragment},
        {"air.kernel", Stage::kKernel},
    }};
    for (const auto& [list, stage] : stages) {
        std::vector<LLVMValueRef> entries(LLVMGetNamedMetadataNumOperands(module_, list));
        if (!entries.empty()) LLVMGetNamedMetadataOperands(module_, list, entries.data());
        for (const LLVMValueRef node : entries) {
            // The function, its outputs, its arguments.
            const std::vector<LLVMValueRef> fields = Operands(node);
            if (fields.size() < 3 || fields[0] == nullptr || LLVMIsAFunction(fields[0]) == nullptr) continue;
            std::size_t length = 0;
            const char* text = LLVMGetValueName2(fields[0], &length);
            if (std::string_view(text, length) != name) continue;

            Entry entry;
            entry.function = fields[0];
            entry.reflection.stage = stage;
            entry.reflection.name = name;
            for (const LLVMValueRef output : Operands(fields[1])) {
                NIGHTCAP_TRY(read, ReadOutput(output));
                entry.reflection.outputs.push_back(std::move(read));
            }
            for (const LLVMValueRef argument : Operands(fields[2])) {
                NIGHTCAP_TRY(read, ReadArgument(argument));
                entry.reflection.arguments.push_back(std::move(read));
            }
            if (entry.reflection.arguments.size() != LLVMCountParams(entry.function)) {
                return fail("AIR entry point " + std::string(name) + " does not describe each of its parameters");
            }
            return entry;
        }
    }
    return fail("AIR module has no entry point named " + std::string(name));
}

}  // namespace nightcap::air
