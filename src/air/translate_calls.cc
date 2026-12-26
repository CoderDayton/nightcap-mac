// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <utility>

#include "translator.h"

namespace nightcap::air {
namespace {

// Drops the type an intrinsic's name ends with: ".f32", ".v3f32", ".i1".
std::string_view WithoutType(std::string_view name) {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos) return name;
    std::string_view type = name.substr(dot + 1);
    if (type.size() >= 2 && type[0] == 'v' && type[1] >= '2' && type[1] <= '4') type.remove_prefix(2);
    if (type.empty() || (type[0] != 'f' && type[0] != 'i')) return name;
    for (const char c : type.substr(1)) {
        if (c < '0' || c > '9') return name;
    }
    return name.substr(0, dot);
}

bool Take(std::string_view& text, std::string_view prefix) {
    if (!text.starts_with(prefix)) return false;
    text.remove_prefix(prefix.size());
    return true;
}

bool IsZero(LLVMValueRef value) { return LLVMIsAConstant(value) != nullptr && LLVMIsNull(value) != 0; }

}  // namespace

Spirv::Id Translator::Call(LLVMValueRef call) {
    const LLVMValueRef callee = LLVMGetCalledValue(call);
    std::size_t length = 0;
    const char* text = LLVMGetValueName2(callee, &length);
    const std::string_view name(text, length);
    const auto argument = [&](unsigned i) { return LLVMGetOperand(call, i); };

    if (name.starts_with("llvm.")) {
        Memory(call, name);
        return 0;
    }
    if (name.starts_with("air.convert.")) return Convert(call, name);
    if (name.find("_texture_") != std::string_view::npos) return Texture(call, name);
    if (name == "air.discard_fragment") {
        // Metal's discard lets the function run on, as a demotion does.
        spirv_.Capability(spv::Capability::DemoteToHelperInvocation);
        spirv_.Emit(spv::Op::OpDemoteToHelperInvocation);
        return 0;
    }
    if (name == "air.wg.barrier") {
        const Id workgroup = spirv_.ConstantUint(static_cast<std::uint32_t>(spv::Scope::Workgroup));
        const Id semantics = spirv_.ConstantUint(static_cast<std::uint32_t>(spv::MemorySemanticsMask::AcquireRelease) |
                                                 static_cast<std::uint32_t>(spv::MemorySemanticsMask::WorkgroupMemory));
        spirv_.Emit(spv::Op::OpControlBarrier, {workgroup, workgroup, semantics});
        return 0;
    }
    if (name.starts_with("air.atomic.global.add.")) {
        const Id device = spirv_.ConstantUint(static_cast<std::uint32_t>(spv::Scope::Device));
        const Id relaxed = spirv_.ConstantUint(0);
        return spirv_.Value(spv::Op::OpAtomicIAdd, spirv_.Uint(),
                            {WordAt(PointerOf(argument(0)), 0), device, relaxed, Use(argument(1))});
    }
    if (name.starts_with("air.")) return Math(call, name);

    const auto function = functions_.find(callee);
    if (function == functions_.end()) return Bad("a call to " + std::string(name));
    std::vector<std::uint32_t> operands{function->second};
    for (unsigned i = 0; i < LLVMGetNumArgOperands(call); ++i) operands.push_back(Use(argument(i)));
    return spirv_.Value(spv::Op::OpFunctionCall, TypeOf(LLVMTypeOf(call)), operands);
}

Spirv::Id Translator::Math(LLVMValueRef call, std::string_view name) {
    const Shape shape = ShapeOf(LLVMTypeOf(call));
    const Id type = TypeOf(shape);
    const std::string_view base = WithoutType(name).substr(4);
    const unsigned count = LLVMGetNumArgOperands(call);
    const auto argument = [&](unsigned i) { return Use(LLVMGetOperand(call, i)); };

    // Named after GLSL.std.450, and taking the call's arguments as they are.
    constexpr std::array<std::pair<std::string_view, GLSLstd450>, 23> extended{{
        {"fast_clamp", GLSLstd450NClamp}, {"fast_fmax", GLSLstd450NMax},   {"fast_fmin", GLSLstd450NMin},
        {"fast_fract", GLSLstd450Fract},  {"fast_sqrt", GLSLstd450Sqrt},   {"fast_rsqrt", GLSLstd450InverseSqrt},
        {"fast_fabs", GLSLstd450FAbs},    {"fast_floor", GLSLstd450Floor}, {"fast_ceil", GLSLstd450Ceil},
        {"fast_exp", GLSLstd450Exp},      {"fast_exp2", GLSLstd450Exp2},   {"fast_log2", GLSLstd450Log2},
        {"fast_pow", GLSLstd450Pow},      {"fast_sin", GLSLstd450Sin},     {"fast_cos", GLSLstd450Cos},
        {"fast_atan", GLSLstd450Atan},    {"fast_atan2", GLSLstd450Atan2}, {"fast_rint", GLSLstd450RoundEven},
        {"fma", GLSLstd450Fma},           {"sign", GLSLstd450FSign},       {"clamp.s", GLSLstd450SClamp},
        {"max.s", GLSLstd450SMax},        {"min.u", GLSLstd450UMin},
    }};
    for (const auto& [intrinsic, instruction] : extended) {
        if (base != intrinsic) continue;
        if (count == 1) return spirv_.Extended(instruction, type, {argument(0)});
        if (count == 2) return spirv_.Extended(instruction, type, {argument(0), argument(1)});
        if (count == 3) return spirv_.Extended(instruction, type, {argument(0), argument(1), argument(2)});
    }
    constexpr std::array<std::pair<std::string_view, spv::Op>, 7> plain{{
        {"dfdx", spv::Op::OpDPdx},
        {"dfdy", spv::Op::OpDPdy},
        {"fwidth", spv::Op::OpFwidth},
        {"popcount", spv::Op::OpBitCount},
        {"any", spv::Op::OpAny},
        {"all", spv::Op::OpAll},
        {"dot", spv::Op::OpDot},
    }};
    for (const auto& [intrinsic, op] : plain) {
        if (base != intrinsic) continue;
        if (op == spv::Op::OpDot) return spirv_.Value(op, type, {argument(0), argument(1)});
        return spirv_.Value(op, type, {argument(0)});
    }

    if (base == "mix") {
        // NVIDIA and llvmpipe compute FMix as x + (y - x) * a, which rounds y to x's precision even where a is 1.
        // Under a huge fog color, as in Nullscape, that crushes the scene's grays to navy and magenta. Written out,
        // and kept from being fused, a = 1 gives y exactly.
        const Id x = argument(0), y = argument(1), a = argument(2);
        const auto exact = [&](spv::Op op, Id left, Id right) {
            const Id value = spirv_.Value(op, type, {left, right});
            spirv_.Decorate(value, spv::Decoration::NoContraction);
            return value;
        };
        const Id rest = exact(spv::Op::OpFSub, Splat(shape, spirv_.ConstantFloat(1.0F)), a);
        return exact(spv::Op::OpFAdd, exact(spv::Op::OpFMul, x, rest), exact(spv::Op::OpFMul, y, a));
    }
    if (base == "abs.s") return spirv_.Extended(GLSLstd450SAbs, type, {argument(0)});
    if (base == "fast_round") {
        // Halves round away from zero in Metal; GLSL's Round leaves them open.
        const Id value = argument(0);
        const Id size = spirv_.Extended(GLSLstd450FAbs, type, {value});
        const Id half = Splat(shape, spirv_.ConstantFloat(0.5F));
        const Id rounded = spirv_.Extended(GLSLstd450Floor, type, {spirv_.Value(spv::Op::OpFAdd, type, {size, half})});
        return spirv_.Value(spv::Op::OpFMul, type, {spirv_.Extended(GLSLstd450FSign, type, {value}), rounded});
    }
    if (base == "clz") {
        // Metal counts 32 leading zeros in 0: FindUMsb's -1 there gives it.
        const Id top = spirv_.Extended(GLSLstd450FindUMsb, type, {argument(0)});
        return spirv_.Value(spv::Op::OpISub, type, {Splat(shape, spirv_.ConstantUint(31)), top});
    }
    if (base == "ctz") {
        const Id value = argument(0);
        const Id low = spirv_.Extended(GLSLstd450FindILsb, type, {value});
        const Id zero = spirv_.Value(spv::Op::OpIEqual, spirv_.Vector(spirv_.Bool(), shape.count),
                                     {value, Splat(shape, spirv_.ConstantUint(0))});
        return spirv_.Value(spv::Op::OpSelect, type, {zero, Splat(shape, spirv_.ConstantUint(32)), low});
    }
    return Bad("the AIR intrinsic " + std::string(name));
}

Spirv::Id Translator::Convert(LLVMValueRef call, std::string_view name) {
    // The name's kinds are f (float), s (signed) and u (unsigned): to, then from.
    const std::string_view kinds = name.substr(std::string_view("air.convert.").size());
    const std::size_t second = kinds.find('.', 2);
    if (kinds.size() < 2 || second == std::string_view::npos || second + 1 >= kinds.size()) {
        return Bad("the AIR intrinsic " + std::string(name));
    }
    const char to_kind = kinds[0];
    const char from_kind = kinds[second + 1];
    const LLVMValueRef source = LLVMGetOperand(call, 0);
    const Shape from = ShapeOf(LLVMTypeOf(source));
    const Shape to = ShapeOf(LLVMTypeOf(call));
    const Id type = TypeOf(to);
    const Id value = Use(source);

    if (to_kind == 'f' && from.kind == Shape::Kind::kBool) {
        return spirv_.Value(spv::Op::OpSelect, type,
                            {value, Splat(to, spirv_.ConstantFloat(1.0F)), Splat(to, spirv_.ConstantFloat(0.0F))});
    }
    if (to_kind == 'f' && from.kind == Shape::Kind::kInt) {
        if (from_kind == 'u') return spirv_.Value(spv::Op::OpConvertUToF, type, {value});
        return spirv_.Value(spv::Op::OpConvertSToF, type, {SignExtend(value, from)});
    }
    if (to_kind == 'f' && from.kind == Shape::Kind::kHalf && from.count == 1) {
        const Id pair = spirv_.Extended(GLSLstd450UnpackHalf2x16, spirv_.Vector(spirv_.Float(), 2), {value});
        return spirv_.Value(spv::Op::OpCompositeExtract, type, {pair, 0});
    }
    if (from.kind == Shape::Kind::kFloat && to.kind == Shape::Kind::kInt) {
        // Metal clamps to the integer's range, where SPIR-V leaves the result
        // open. These are the nearest floats inside the 32-bit ranges.
        const bool is_signed = to_kind == 's';
        const Id low = Splat(from, spirv_.ConstantFloat(is_signed ? -2147483648.0F : 0.0F));
        const Id high = Splat(from, spirv_.ConstantFloat(is_signed ? 2147483520.0F : 4294967040.0F));
        const Id clamped = spirv_.Extended(GLSLstd450FClamp, TypeOf(from), {value, low, high});
        return Narrow(spirv_.Value(is_signed ? spv::Op::OpConvertFToS : spv::Op::OpConvertFToU, type, {clamped}), to);
    }
    return Bad("the AIR intrinsic " + std::string(name));
}

Spirv::Id Translator::TexelType(Scalar texel) {
    if (texel == Scalar::kFloat) return spirv_.Float();
    return texel == Scalar::kInt ? spirv_.Int() : spirv_.Uint();
}

Spirv::Id Translator::ImageOf(LLVMValueRef texture, const Resource** resource) {
    const auto found = resources_.find(texture);
    if (found == resources_.end()) {
        *resource = nullptr;
        return Bad("a texture or sampler that is not an argument");
    }
    *resource = &found->second;
    return spirv_.Value(spv::Op::OpLoad, found->second.type, {found->second.variable});
}

Spirv::Id Translator::Texture(LLVMValueRef call, std::string_view name) {
    enum class Action { kSample, kGather, kRead, kWrite, kWidth, kHeight };
    constexpr std::array<std::pair<std::string_view, Action>, 6> actions{{
        {"air.sample_texture_", Action::kSample},
        {"air.gather_texture_", Action::kGather},
        {"air.read_texture_", Action::kRead},
        {"air.write_texture_", Action::kWrite},
        {"air.get_width_texture_", Action::kWidth},
        {"air.get_height_texture_", Action::kHeight},
    }};
    std::string_view rest = name;
    const Action* action = nullptr;
    for (const auto& [prefix, value] : actions) {
        if (Take(rest, prefix)) action = &value;
    }
    if (action == nullptr) return Bad("the AIR intrinsic " + std::string(name));
    const bool gradient = rest.find("_grad") != std::string_view::npos;

    unsigned next = 0;
    const auto take = [&] { return LLVMGetOperand(call, next++); };
    const Resource* texture = nullptr;
    const Id image = ImageOf(take(), &texture);
    if (texture == nullptr) return 0;
    const TextureShape shape = texture->argument->shape;
    const bool storage = IsStorage(texture->argument->access);
    const bool arrayed = shape == TextureShape::k2DArray;
    const bool multisampled = shape == TextureShape::k2DMultisample;
    const bool integer = texture->argument->texel != Scalar::kFloat;
    const bool flat = shape == TextureShape::k2D || shape == TextureShape::k2DArray || multisampled;
    const std::uint32_t slot = texture->argument->index;
    // What SPIR-V's image instructions return and take as a texel.
    const Id texel = spirv_.Vector(TexelType(texture->argument->texel), 4);
    const Id result = TypeOf(LLVMTypeOf(call));
    const auto from_texel = [&](Id value) {
        return integer ? spirv_.Value(spv::Op::OpBitcast, result, {value}) : value;
    };

    if (*action == Action::kWidth || *action == Action::kHeight) {
        spirv_.Capability(spv::Capability::ImageQuery);
        const std::uint32_t sizes = shape == TextureShape::k2D || multisampled || shape == TextureShape::kCube ? 2 : 3;
        const Id type = spirv_.Vector(spirv_.Uint(), sizes);
        const Id size = storage || multisampled
                            ? spirv_.Value(spv::Op::OpImageQuerySize, type, {image})
                            : spirv_.Value(spv::Op::OpImageQuerySizeLod, type, {image, Use(take())});
        const Id side =
            spirv_.Value(spv::Op::OpCompositeExtract, spirv_.Uint(), {size, *action == Action::kWidth ? 0u : 1u});
        if (position_ == nullptr || !flat) return side;
        // A scaled texture's size as the client asked for it.
        const Id made = spirv_.Value(spv::Op::OpConvertUToF, spirv_.Float(), {side});
        const Id scale = spirv_.Value(spv::Op::OpCompositeExtract, spirv_.Float(),
                                      {TextureScale(slot), *action == Action::kWidth ? 0u : 1u});
        const Id asked = spirv_.Value(spv::Op::OpFDiv, spirv_.Float(), {made, scale});
        const Id rounded = spirv_.Value(spv::Op::OpFAdd, spirv_.Float(), {asked, spirv_.ConstantFloat(0.5F)});
        return spirv_.Value(spv::Op::OpConvertFToU, spirv_.Uint(), {rounded});
    }

    Id sampled = 0;
    if (*action == Action::kSample || *action == Action::kGather) {
        const Resource* sampler = nullptr;
        const Id loaded = ImageOf(take(), &sampler);
        if (sampler == nullptr) return 0;
        const Id pair = spirv_.Type(spv::Op::OpTypeSampledImage, {texture->type});
        sampled = spirv_.Value(spv::Op::OpSampledImage, pair, {image, loaded});
    }

    // The coordinate, with the array slice as its last component.
    const LLVMValueRef where = take();
    Id coordinate = Use(where);
    if (arrayed) {
        const bool real = ShapeOf(LLVMTypeOf(where)).kind == Shape::Kind::kFloat;
        Id slice = Use(take());
        if (real) slice = spirv_.Value(spv::Op::OpConvertUToF, spirv_.Float(), {slice});
        coordinate = spirv_.Value(spv::Op::OpCompositeConstruct,
                                  spirv_.Vector(real ? spirv_.Float() : spirv_.Uint(), 3), {coordinate, slice});
    }

    // A texel offset: none when it is zero, and only a constant otherwise.
    std::uint32_t mask = 0;
    std::vector<std::uint32_t> extras;
    const auto offset = [&] {
        ++next;
        const LLVMValueRef value = take();
        if (IsZero(value)) return;
        if (LLVMIsAConstant(value) == nullptr) {
            Bad("a texel offset chosen at run time");
            return;
        }
        mask |= static_cast<std::uint32_t>(spv::ImageOperandsMask::ConstOffset);
        extras.push_back(Use(value));
    };
    const auto finish = [&](spv::Op op, std::vector<std::uint32_t> operands) {
        if (mask != 0) {
            operands.push_back(mask);
            operands.insert(operands.end(), extras.begin(), extras.end());
        }
        return from_texel(spirv_.Value(op, texel, operands));
    };

    switch (*action) {
    case Action::kSample: {
        if (gradient) {
            mask |= static_cast<std::uint32_t>(spv::ImageOperandsMask::Grad);
            extras.push_back(Use(take()));
            extras.push_back(Use(take()));
            offset();
            return finish(spv::Op::OpImageSampleExplicitLod, {sampled, coordinate});
        }
        if (shape != TextureShape::kCube) offset();
        // Then a flag and a number: a level of detail when the flag is set,
        // a bias on the level the derivatives give when it is not.
        const LLVMValueRef flag = take();
        const LLVMValueRef number = take();
        if (LLVMIsAConstantInt(flag) == nullptr) return Bad("a sampling mode chosen at run time");
        const bool level = LLVMConstIntGetZExtValue(flag) != 0;
        // Only fragments have derivatives; elsewhere the number is the level.
        if (level || entry_.reflection.stage != Stage::kFragment) {
            mask |= static_cast<std::uint32_t>(spv::ImageOperandsMask::Lod);
            extras.insert(extras.begin(), Use(number));
            return finish(spv::Op::OpImageSampleExplicitLod, {sampled, coordinate});
        }
        if (!IsZero(number)) {
            mask |= static_cast<std::uint32_t>(spv::ImageOperandsMask::Bias);
            extras.insert(extras.begin(), Use(number));
        }
        return finish(spv::Op::OpImageSampleImplicitLod, {sampled, coordinate});
    }
    case Action::kGather: {
        offset();
        return finish(spv::Op::OpImageGather, {sampled, coordinate, Use(take())});
    }
    case Action::kRead: {
        if (position_ != nullptr && flat) {
            // The client's whole-texel coordinate, made smaller with its texture.
            const Id pair = spirv_.Vector(spirv_.Uint(), 2);
            const Id floats = spirv_.Vector(spirv_.Float(), 2);
            const Id xy =
                arrayed ? spirv_.Value(spv::Op::OpVectorShuffle, pair, {coordinate, coordinate, 0, 1}) : coordinate;
            const Id scales = TextureScale(slot);
            const Id real = spirv_.Value(spv::Op::OpConvertUToF, floats, {xy});
            const Id made = spirv_.Value(spv::Op::OpFMul, floats, {real, scales});
            const Id whole = spirv_.Value(spv::Op::OpConvertFToU, pair, {made});
            coordinate = arrayed ? spirv_.Value(spv::Op::OpVectorShuffle, spirv_.Vector(spirv_.Uint(), 3),
                                                {whole, coordinate, 0, 1, 4})
                                 : whole;
        }
        if (storage) return finish(spv::Op::OpImageRead, {image, coordinate});
        const spv::ImageOperandsMask which =
            multisampled ? spv::ImageOperandsMask::Sample : spv::ImageOperandsMask::Lod;
        mask |= static_cast<std::uint32_t>(which);
        extras.push_back(Use(take()));
        return finish(spv::Op::OpImageFetch, {image, coordinate});
    }
    case Action::kWrite: {
        Id value = Use(take());
        if (integer) value = spirv_.Value(spv::Op::OpBitcast, texel, {value});
        spirv_.Emit(spv::Op::OpImageWrite, {image, coordinate, value});
        return 0;
    }
    case Action::kWidth:
    case Action::kHeight: break;
    }
    return 0;
}

}  // namespace nightcap::air
