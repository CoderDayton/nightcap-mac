// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/air/translate.h"

#include <llvm/Config/llvm-config.h>

#include <algorithm>
#include <utility>

#include "translator.h"
#include "uniform_blocks.h"

namespace nightcap::air {
namespace {

std::uint32_t Word(auto value) { return static_cast<std::uint32_t>(value); }

bool HasRoute(const std::vector<Flow>& code) {
    return std::any_of(code.begin(), code.end(), [](const Flow& flow) {
        return flow.kind == Flow::Kind::kSetRoute || HasRoute(flow.body) || HasRoute(flow.otherwise);
    });
}

enum class Ending { kReturn, kUnreachable, kBranch, kSwitch, kOther };

// LLVM 23 split `br` into two opcodes, so a branch is told by what it is not.
Ending EndingOf(LLVMValueRef last) {
    if (last == nullptr) return Ending::kOther;
    if (LLVMIsAReturnInst(last) != nullptr) return Ending::kReturn;
    if (LLVMIsAUnreachableInst(last) != nullptr) return Ending::kUnreachable;
    if (LLVMIsASwitchInst(last) != nullptr) return Ending::kSwitch;
    switch (LLVMGetInstructionOpcode(last)) {
    case LLVMIndirectBr:
    case LLVMInvoke:
    case LLVMCallBr:
    case LLVMResume:
    case LLVMCleanupRet:
    case LLVMCatchRet:
    case LLVMCatchSwitch: return Ending::kOther;
    default: return Ending::kBranch;
    }
}

// The constant that sends a switch to its successor `way`, counted from 1.
LLVMValueRef SwitchCase(LLVMValueRef last, unsigned way) {
#if LLVM_VERSION_MAJOR >= 22
    return LLVMGetSwitchCaseValue(last, way);
#else
    // Operands: the value, the default, then each case's constant and target.
    return LLVMGetOperand(last, way * 2);
#endif
}

template <typename Visit>
void ForEachInstruction(LLVMBasicBlockRef block, Visit visit) {
    for (LLVMValueRef i = LLVMGetFirstInstruction(block); i != nullptr; i = LLVMGetNextInstruction(i)) visit(i);
}

}  // namespace

Translator::Translator(const Module& module, const Module::Entry& entry)
    : module_(module), entry_(entry), layout_(LLVMGetModuleDataLayout(module.get())) {}

Result<std::vector<std::uint32_t>> Translator::Run() {
    spirv_.Capability(spv::Capability::Shader);
    std::vector<LLVMValueRef> helpers;
    for (LLVMValueRef f = LLVMGetFirstFunction(module_.get()); f != nullptr; f = LLVMGetNextFunction(f)) {
        if (LLVMCountBasicBlocks(f) == 0) continue;
        functions_[f] = spirv_.NewId();
        if (f != entry_.function) helpers.push_back(f);
    }
    DeclareInterface();
    for (const LLVMValueRef helper : helpers) TranslateFunction(helper, false);
    TranslateFunction(entry_.function, true);

    const Id main = functions_[entry_.function];
    switch (entry_.reflection.stage) {
    case Stage::kVertex: spirv_.EntryPoint(spv::ExecutionModel::Vertex, main, "main", interface_); break;
    case Stage::kFragment:
        spirv_.EntryPoint(spv::ExecutionModel::Fragment, main, "main", interface_);
        spirv_.ExecutionMode(main, spv::ExecutionMode::OriginUpperLeft);
        break;
    case Stage::kKernel: {
        spirv_.EntryPoint(spv::ExecutionModel::GLCompute, main, "main", interface_);
        const Id x = spirv_.SpecConstant(kThreadgroupSizeSpecIds[0], 1);
        const Id y = spirv_.SpecConstant(kThreadgroupSizeSpecIds[1], 1);
        const Id z = spirv_.SpecConstant(kThreadgroupSizeSpecIds[2], 1);
        spirv_.ExecutionMode(main, spv::ExecutionMode::LocalSizeId, {x, y, z});
        break;
    }
    }
    const bool writes_depth = std::any_of(entry_.reflection.outputs.begin(), entry_.reflection.outputs.end(),
                                          [](const Output& output) { return output.kind == Output::Kind::kDepth; });
    if (writes_depth) spirv_.ExecutionMode(main, spv::ExecutionMode::DepthReplacing);
    if (!error_.empty()) return fail("AIR function " + entry_.reflection.name + " uses " + error_);
    return spirv_.Finish();
}

Spirv::Id Translator::InterfaceType(std::string_view type_name, LLVMTypeRef type) {
    const Shape shape = ShapeOf(type);
    // Every integer is unsigned inside; the variable keeps Metal's type, which
    // the vertex attribute or render target format has to match.
    if (shape.kind == Shape::Kind::kInt && type_name.starts_with("int")) {
        return spirv_.Vector(spirv_.Int(), shape.count);
    }
    return TypeOf(shape);
}

Spirv::Id Translator::DeclareVariable(spv::StorageClass storage, Id type) {
    const Id variable = spirv_.Variable(spirv_.Pointer(storage, type), storage);
    interface_.push_back(variable);
    return variable;
}

Spirv::Id Translator::PushMember(Id type, std::uint32_t after_buffers) {
    const Id member = spirv_.Value(
        spv::Op::OpAccessChain, spirv_.Pointer(spv::StorageClass::PushConstant, type),
        {buffer_offsets_, spirv_.ConstantUint(static_cast<std::uint32_t>(buffers_.size()) + after_buffers)});
    return spirv_.Value(spv::Op::OpLoad, type, {member});
}

Spirv::Id Translator::TextureScale(std::uint32_t slot) {
    const Id floats = spirv_.Vector(spirv_.Float(), 2);
    const Id unit = spirv_.ConstantFloat(1.0F);
    const Id one = spirv_.Constant(floats, spv::Op::OpConstantComposite, {unit, unit});
    if (position_ == nullptr || slot >= kMostScaledTextureSlots) return one;
    const Id mask = PushMember(spirv_.Uint(), 0);
    const Id bit = spirv_.Value(spv::Op::OpBitwiseAnd, spirv_.Uint(), {mask, spirv_.ConstantUint(1U << slot)});
    const Id set = spirv_.Value(spv::Op::OpINotEqual, spirv_.Bool(), {bit, spirv_.ConstantUint(0)});
    return spirv_.Value(spv::Op::OpSelect, floats, {set, PushMember(floats, 1), one});
}

void Translator::DeclareInterface() {
    const std::vector<Argument>& arguments = entry_.reflection.arguments;
    for (unsigned i = 0; i < arguments.size(); ++i) DeclareArgument(arguments[i], LLVMGetParam(entry_.function, i));
    if (position_ != nullptr && buffers_.size() > kMostBuffersWithPosition) {
        Bad("more buffers than Nightcap passes offsets for beside its position's scale");
    }
    if (!buffers_.empty() || position_ != nullptr) {
        std::vector<std::uint32_t> members(buffers_.size(), spirv_.Uint());
        if (position_ != nullptr) {
            const Id floats = spirv_.Vector(spirv_.Float(), 2);
            members.insert(members.end(), {spirv_.Uint(), floats, floats});
        }
        const Id block = spirv_.Type(spv::Op::OpTypeStruct, members);
        spirv_.Decorate(block, spv::Decoration::Block);
        for (std::uint32_t i = 0; i < buffers_.size(); ++i) {
            spirv_.MemberDecorate(block, i, spv::Decoration::Offset,
                                  {BufferOffsetPushConstant(entry_.reflection.stage, i)});
        }
        if (position_ != nullptr) {
            const auto first = static_cast<std::uint32_t>(buffers_.size());
            spirv_.MemberDecorate(block, first, spv::Decoration::Offset, {kScaledTexturesPushConstant});
            spirv_.MemberDecorate(block, first + 1, spv::Decoration::Offset, {kTextureScalePushConstant});
            spirv_.MemberDecorate(block, first + 2, spv::Decoration::Offset, {kPositionScalePushConstant});
        }
        buffer_offsets_ = DeclareVariable(spv::StorageClass::PushConstant, block);
    }

    const std::vector<Output>& outputs = entry_.reflection.outputs;
    const LLVMTypeRef returned = LLVMGetReturnType(LLVMGlobalGetValueType(entry_.function));
    if (LLVMGetTypeKind(returned) == LLVMStructTypeKind) {
        if (LLVMCountStructElementTypes(returned) != outputs.size()) {
            Bad("a different number of outputs than it describes");
            return;
        }
        for (unsigned i = 0; i < outputs.size(); ++i) DeclareOutput(outputs[i], LLVMStructGetTypeAtIndex(returned, i));
    } else if (LLVMGetTypeKind(returned) != LLVMVoidTypeKind && outputs.size() == 1) {
        DeclareOutput(outputs[0], returned);
    } else if (!outputs.empty() || LLVMGetTypeKind(returned) != LLVMVoidTypeKind) {
        Bad("a different number of outputs than it describes");
    }

    // Vulkan draws points only from a shader that stores their size.
    const bool sized = std::ranges::any_of(outputs, [](const Output& o) { return o.kind == Output::Kind::kPointSize; });
    if (entry_.reflection.stage == Stage::kVertex && !sized) {
        default_point_size_ = DeclareVariable(spv::StorageClass::Output, spirv_.Float());
        spirv_.Decorate(default_point_size_, spv::Decoration::BuiltIn, {Word(spv::BuiltIn::PointSize)});
    }
}

void Translator::DeclareOutput(const Output& output, LLVMTypeRef type) {
    Interface declared;
    declared.type = InterfaceType(output.type_name, type);
    declared.variable = DeclareVariable(spv::StorageClass::Output, declared.type);
    const auto builtin = [&](spv::BuiltIn which) {
        spirv_.Decorate(declared.variable, spv::Decoration::BuiltIn, {Word(which)});
    };
    switch (output.kind) {
    case Output::Kind::kVarying:
    case Output::Kind::kRenderTarget:
        spirv_.Decorate(declared.variable, spv::Decoration::Location, {output.index});
        break;
    case Output::Kind::kPosition:
        builtin(spv::BuiltIn::Position);
        spirv_.Decorate(declared.variable, spv::Decoration::Invariant, {});
        break;
    case Output::Kind::kPointSize: builtin(spv::BuiltIn::PointSize); break;
    case Output::Kind::kDepth: builtin(spv::BuiltIn::FragDepth); break;
    }
    outputs_.push_back(declared);
}

void Translator::DeclareArgument(const Argument& argument, LLVMValueRef parameter) {
    const LLVMTypeRef type = LLVMTypeOf(parameter);
    const Stage stage = entry_.reflection.stage;
    const auto input = [&](Id declared) {
        const Id variable = DeclareVariable(spv::StorageClass::Input, declared);
        loaded_inputs_.push_back({parameter, variable, declared});
        return variable;
    };
    const auto builtin = [&](spv::BuiltIn which, Id declared) {
        spirv_.Decorate(input(declared), spv::Decoration::BuiltIn, {Word(which)});
    };
    const auto bind = [&](Id variable, SlotKind kind) {
        spirv_.Decorate(variable, spv::Decoration::DescriptorSet, {DescriptorSet(kind)});
        spirv_.Decorate(variable, spv::Decoration::Binding, {DescriptorBinding(stage, kind, argument.index)});
    };

    using Kind = Argument::Kind;
    switch (argument.kind) {
    case Kind::kVertexInput:
    case Kind::kFragmentInput: {
        const Id variable = input(InterfaceType(argument.type_name, type));
        spirv_.Decorate(variable, spv::Decoration::Location, {argument.index});
        if (argument.kind == Kind::kVertexInput) return;
        // Vulkan has integers flat whether or not the shader says so.
        const bool integer = ShapeOf(type).kind == Shape::Kind::kInt;
        if (integer || argument.interpolation == Interpolation::kFlat) {
            spirv_.Decorate(variable, spv::Decoration::Flat);
        } else if (argument.interpolation == Interpolation::kNoPerspective) {
            spirv_.Decorate(variable, spv::Decoration::NoPerspective);
        } else if (argument.interpolation == Interpolation::kCentroid) {
            spirv_.Decorate(variable, spv::Decoration::Centroid);
        }
        return;
    }
    case Kind::kPosition:
        position_ = parameter;
        return builtin(spv::BuiltIn::FragCoord, spirv_.Vector(spirv_.Float(), 4));
    case Kind::kFrontFacing: return builtin(spv::BuiltIn::FrontFacing, spirv_.Bool());
    case Kind::kInstanceId: return builtin(spv::BuiltIn::InstanceIndex, spirv_.Int());
    case Kind::kVertexId: return builtin(spv::BuiltIn::VertexIndex, spirv_.Int());
    case Kind::kThreadPositionInGrid: return builtin(spv::BuiltIn::GlobalInvocationId, spirv_.Vector(spirv_.Uint(), 3));
    case Kind::kThreadPositionInThreadgroup:
        return builtin(spv::BuiltIn::LocalInvocationId, spirv_.Vector(spirv_.Uint(), 3));
    case Kind::kThreadIndexInThreadgroup: return builtin(spv::BuiltIn::LocalInvocationIndex, spirv_.Uint());
    case Kind::kBuffer: {
        if (argument.uniform) {
            Id& block = uniform_blocks_[argument.buffer_size];
            if (block == 0) {
                block = spirv_.Type(spv::Op::OpTypeStruct, {spirv_.RowArray(argument.buffer_size / 16)});
                spirv_.Decorate(block, spv::Decoration::Block);
                spirv_.MemberDecorate(block, 0, spv::Decoration::Offset, {0});
            }
            const Id variable = DeclareVariable(spv::StorageClass::Uniform, block);
            bind(variable, SlotKind::kBuffer);
            regions_[parameter] = {variable, spv::StorageClass::Uniform, 0};
            return;
        }
        if (buffer_block_ == 0) {
            buffer_block_ = spirv_.Type(spv::Op::OpTypeStruct, {spirv_.WordArray(0)});
            spirv_.Decorate(buffer_block_, spv::Decoration::Block);
            spirv_.MemberDecorate(buffer_block_, 0, spv::Decoration::Offset, {0});
        }
        const Id variable = DeclareVariable(spv::StorageClass::StorageBuffer, buffer_block_);
        bind(variable, SlotKind::kBuffer);
        if (argument.access == Access::kRead) spirv_.Decorate(variable, spv::Decoration::NonWritable);
        regions_[parameter] = {variable, spv::StorageClass::StorageBuffer, 0};
        buffers_.push_back(parameter);
        if (buffers_.size() > kMostBuffersPerStage) Bad("more buffers than Nightcap passes offsets for");
        return;
    }
    case Kind::kSampler: {
        const Id sampler = spirv_.Type(spv::Op::OpTypeSampler);
        const Id variable = DeclareVariable(spv::StorageClass::UniformConstant, sampler);
        bind(variable, SlotKind::kSampler);
        resources_[parameter] = {variable, sampler, &argument};
        return;
    }
    case Kind::kTexture: {
        const Id texel = TexelType(argument.texel);
        const spv::Dim dim = argument.shape == TextureShape::k3D     ? spv::Dim::Dim3D
                             : argument.shape == TextureShape::kCube ? spv::Dim::Cube
                                                                     : spv::Dim::Dim2D;
        const bool sampled = !IsStorage(argument.access);
        // Texel, dimension, not a depth image, arrayed, multisampled, sampled
        // (1) or storage (2), and no fixed format: Metal's is not in the shader.
        const Id image =
            spirv_.Type(spv::Op::OpTypeImage, {texel, Word(dim), 0, argument.shape == TextureShape::k2DArray ? 1u : 0u,
                                               argument.shape == TextureShape::k2DMultisample ? 1u : 0u,
                                               sampled ? 1u : 2u, Word(spv::ImageFormat::Unknown)});
        const Id variable = DeclareVariable(spv::StorageClass::UniformConstant, image);
        bind(variable, SlotKind::kTexture);
        if (!sampled) spirv_.Capability(spv::Capability::StorageImageWriteWithoutFormat);
        if (argument.access == Access::kWrite) spirv_.Decorate(variable, spv::Decoration::NonReadable);
        if (argument.access == Access::kReadWrite) spirv_.Capability(spv::Capability::StorageImageReadWithoutFormat);
        resources_[parameter] = {variable, image, &argument};
        return;
    }
    }
}

void Translator::EnsureOpen() {
    if (open_) return;
    spirv_.Label();
    open_ = true;
}

void Translator::EnterBlock(LLVMBasicBlockRef block) {
    block_ = block;
    block_values_.clear();
    block_pointers_.clear();
}

Spirv::Id Translator::SwitchTest(LLVMValueRef last, unsigned way) {
    return spirv_.Value(spv::Op::OpIEqual, spirv_.Bool(), {Use(LLVMGetOperand(last, 0)), Use(SwitchCase(last, way))});
}

FlowGraph Translator::BuildGraph(LLVMValueRef function) {
    nodes_.clear();
    node_of_.clear();
    for (LLVMBasicBlockRef b = LLVMGetFirstBasicBlock(function); b != nullptr; b = LLVMGetNextBasicBlock(b)) {
        node_of_[b] = static_cast<int>(nodes_.size());
        nodes_.push_back({b, 0});
    }
    FlowGraph graph;
    graph.successors.resize(nodes_.size());
    const std::size_t blocks = nodes_.size();
    for (std::size_t i = 0; i < blocks; ++i) {
        const LLVMValueRef last = LLVMGetBasicBlockTerminator(nodes_[i].block);
        const auto target = [&](unsigned way) { return node_of_.at(LLVMGetSuccessor(last, way)); };
        switch (EndingOf(last)) {
        case Ending::kReturn:
        case Ending::kUnreachable: break;
        case Ending::kBranch:
            graph.successors[i] =
                LLVMGetNumSuccessors(last) == 2 ? std::vector<int>{target(0), target(1)} : std::vector<int>{target(0)};
            break;
        case Ending::kSwitch: {
            // Successor 0 is the default. Each case becomes a two-way test: the
            // block makes the first, and a node of its own each one after.
            const unsigned cases = LLVMGetNumSuccessors(last) - 1;
            std::size_t test = i;
            for (unsigned k = 1; k <= cases; ++k) {
                int next = target(0);
                if (k < cases) {
                    next = static_cast<int>(nodes_.size());
                    nodes_.push_back({nodes_[i].block, k + 1});
                    graph.successors.emplace_back();
                }
                graph.successors[test] = {target(k), next};
                test = static_cast<std::size_t>(next);
            }
            if (cases == 0) graph.successors[i] = {target(0)};
            break;
        }
        case Ending::kOther: Bad("a block that ends in something other than a branch or a return");
        }
    }
    return graph;
}

void Translator::TranslateFunction(LLVMValueRef function, bool entry) {
    is_entry_ = entry;
    values_.clear();
    phis_.clear();
    spilled_.clear();
    conditions_.clear();
    scopes_.clear();
    graph_ = BuildGraph(function);
    const Result<std::vector<Flow>> flow = Structure(graph_);
    if (!flow) {
        Bad("control flow SPIR-V cannot express: " + flow.error().message);
        return;
    }
    // A routed branch joins paths that LLVM kept apart, so a value may no
    // longer be computed on every path to its use. Values then cross blocks
    // through variables.
    spill_ = HasRoute(*flow);

    const LLVMTypeRef signature = LLVMGlobalGetValueType(function);
    const Id result = entry ? spirv_.Void() : TypeOf(LLVMGetReturnType(signature));
    std::vector<std::uint32_t> types{result};
    for (unsigned i = 0; !entry && i < LLVMCountParams(function); ++i) {
        types.push_back(TypeOf(LLVMTypeOf(LLVMGetParam(function, i))));
    }
    spirv_.BeginFunction(functions_[function], result, spirv_.Type(spv::Op::OpTypeFunction, types));
    for (unsigned i = 0; !entry && i < LLVMCountParams(function); ++i) {
        values_[LLVMGetParam(function, i)] = spirv_.Value(spv::Op::OpFunctionParameter, types[i + 1], {});
    }
    spirv_.Label();
    open_ = true;

    for (const Interface& input : entry ? loaded_inputs_ : std::vector<Interface>{}) {
        Id value = spirv_.Value(spv::Op::OpLoad, input.type, {input.variable});
        if (input.parameter == position_) {
            const Id pair = spirv_.Vector(spirv_.Float(), 2);
            const Id scale = PushMember(pair, 2);
            const Id xy = spirv_.Value(spv::Op::OpVectorShuffle, pair, {value, value, 0, 1});
            const Id scaled = spirv_.Value(spv::Op::OpFMul, pair, {xy, scale});
            value = spirv_.Value(spv::Op::OpVectorShuffle, input.type, {scaled, value, 0, 1, 4, 5});
        }
        const Id inside = TypeOf(LLVMTypeOf(input.parameter));
        if (inside != input.type) value = spirv_.Value(spv::Op::OpBitcast, inside, {value});
        inputs_[input.parameter] = value;
    }
    for (std::uint32_t i = 0; entry && i < buffers_.size(); ++i) {
        const Id member =
            spirv_.Value(spv::Op::OpAccessChain, spirv_.Pointer(spv::StorageClass::PushConstant, spirv_.Uint()),
                         {buffer_offsets_, spirv_.ConstantUint(i)});
        regions_[buffers_[i]].base = spirv_.Value(spv::Op::OpLoad, spirv_.Uint(), {member});
    }
    for (const Node& node : nodes_) {
        if (node.switch_case != 0) continue;
        ForEachInstruction(node.block, [&](LLVMValueRef instruction) {
            if (LLVMIsAPHINode(instruction) == nullptr) return;
            phis_[instruction] = spirv_.Local(TypeOf(LLVMTypeOf(instruction)));
        });
    }
    if (spill_) {
        route_ = spirv_.Local(spirv_.Uint());
        spirv_.Emit(spv::Op::OpStore, {route_, spirv_.ConstantUint(0)});
    }
    EmitSequence(*flow);
    if (open_) spirv_.Emit(spv::Op::OpUnreachable);
    spirv_.EndFunction();
}

void Translator::EmitSequence(const std::vector<Flow>& code) {
    for (const Flow& flow : code) {
        EnsureOpen();
        switch (flow.kind) {
        case Flow::Kind::kNode: EmitNode(nodes_[static_cast<std::size_t>(flow.id)], flow.id); break;
        case Flow::Kind::kIf:
        case Flow::Kind::kIfRoute: {
            const bool route = flow.kind == Flow::Kind::kIfRoute;
            Id condition = 0;
            if (route) {
                const Id left = spirv_.Value(spv::Op::OpLoad, spirv_.Uint(), {route_});
                condition = spirv_.Value(spv::Op::OpIEqual, spirv_.Bool(),
                                         {left, spirv_.ConstantUint(static_cast<std::uint32_t>(flow.id))});
            } else {
                condition = conditions_[flow.id];
            }
            const Id yes = spirv_.NewId();
            const Id no = spirv_.NewId();
            const Id merge = spirv_.NewId();
            spirv_.Emit(spv::Op::OpSelectionMerge, {merge, 0});
            spirv_.Emit(spv::Op::OpBranchConditional, {condition, yes, no});
            spirv_.Label(yes);
            if (route) spirv_.Emit(spv::Op::OpStore, {route_, spirv_.ConstantUint(0)});
            if (!route) EmitEdge(flow.id, 0);
            EmitSequence(flow.body);
            if (open_) spirv_.Emit(spv::Op::OpBranch, {merge});
            spirv_.Label(no);
            open_ = true;
            if (!route) EmitEdge(flow.id, 1);
            EmitSequence(flow.otherwise);
            if (open_) spirv_.Emit(spv::Op::OpBranch, {merge});
            spirv_.Label(merge);
            open_ = true;
            break;
        }
        case Flow::Kind::kLoop:
        case Flow::Kind::kOnce: {
            const Id header = spirv_.NewId();
            const Id body = spirv_.NewId();
            const Id next = spirv_.NewId();
            const Id merge = spirv_.NewId();
            spirv_.Emit(spv::Op::OpBranch, {header});
            spirv_.Label(header);
            spirv_.Emit(spv::Op::OpLoopMerge, {merge, next, 0});
            spirv_.Emit(spv::Op::OpBranch, {body});
            spirv_.Label(body);
            scopes_.push_back({merge, next});
            EmitSequence(flow.body);
            scopes_.pop_back();
            if (open_) spirv_.Emit(spv::Op::OpBranch, {merge});
            spirv_.Label(next);
            spirv_.Emit(spv::Op::OpBranch, {header});
            spirv_.Label(merge);
            open_ = true;
            break;
        }
        case Flow::Kind::kBreak:
            spirv_.Emit(spv::Op::OpBranch, {scopes_.back().merge});
            open_ = false;
            break;
        case Flow::Kind::kContinue:
            spirv_.Emit(spv::Op::OpBranch, {scopes_.back().next});
            open_ = false;
            break;
        case Flow::Kind::kSetRoute:
            spirv_.Emit(spv::Op::OpStore, {route_, spirv_.ConstantUint(static_cast<std::uint32_t>(flow.id))});
            break;
        }
    }
}

void Translator::EmitNode(const Node& node, int index) {
    EnterBlock(node.block);
    const LLVMValueRef last = LLVMGetBasicBlockTerminator(node.block);
    if (node.switch_case != 0) {
        conditions_[index] = SwitchTest(last, node.switch_case);
        return;
    }
    ForEachInstruction(node.block, [&](LLVMValueRef instruction) {
        if (LLVMIsAPHINode(instruction) == nullptr) return;
        values_[instruction] = spirv_.Value(spv::Op::OpLoad, TypeOf(LLVMTypeOf(instruction)), {phis_[instruction]});
    });
    ForEachInstruction(node.block, [&](LLVMValueRef instruction) {
        if (instruction != last) Instruction(instruction);
    });
    const std::size_t ways = graph_.successors[static_cast<std::size_t>(index)].size();
    switch (EndingOf(last)) {
    case Ending::kReturn: EmitReturn(last); break;
    case Ending::kBranch:
        if (ways == 2) conditions_[index] = Use(LLVMGetCondition(last));
        break;
    case Ending::kSwitch:
        if (ways == 2) conditions_[index] = SwitchTest(last, 1);
        break;
    case Ending::kUnreachable:
    case Ending::kOther:
        spirv_.Emit(spv::Op::OpUnreachable);
        open_ = false;
        break;
    }
    if (ways == 1) EmitEdge(index, 0);
}

// What the branch `way` out of node `from` gives the phis of the block it
// reaches.
void Translator::EmitEdge(int from, std::size_t way) {
    const Node& source = nodes_[static_cast<std::size_t>(from)];
    const Node& target = nodes_[static_cast<std::size_t>(graph_.successors[static_cast<std::size_t>(from)][way])];
    if (target.switch_case != 0) return;
    EnterBlock(source.block);
    // Phis take their values at once: all are read before any is written.
    std::vector<std::pair<Id, Id>> moves;
    ForEachInstruction(target.block, [&](LLVMValueRef phi) {
        if (LLVMIsAPHINode(phi) == nullptr) return;
        for (unsigned i = 0; i < LLVMCountIncoming(phi); ++i) {
            if (LLVMGetIncomingBlock(phi, i) != source.block) continue;
            const LLVMValueRef value = LLVMGetIncomingValue(phi, i);
            const bool pointer = LLVMGetTypeKind(LLVMTypeOf(phi)) == LLVMPointerTypeKind;
            moves.emplace_back(phis_[phi], pointer ? OffsetOf(PointerOf(value)) : Use(value));
            return;
        }
    });
    for (const auto& [variable, value] : moves) spirv_.Emit(spv::Op::OpStore, {variable, value});
}

void Translator::EmitReturn(LLVMValueRef instruction) {
    open_ = false;
    const LLVMValueRef value = LLVMGetNumOperands(instruction) == 0 ? nullptr : LLVMGetOperand(instruction, 0);
    if (!is_entry_) {
        if (value == nullptr) return spirv_.Emit(spv::Op::OpReturn);
        return spirv_.Emit(spv::Op::OpReturnValue, {Use(value)});
    }
    std::vector<Id> members;
    std::vector<Id> types;
    if (value != nullptr && LLVMGetTypeKind(LLVMTypeOf(value)) == LLVMStructTypeKind) {
        members = MembersOf(value);
        for (unsigned i = 0; i < members.size(); ++i) {
            types.push_back(TypeOf(LLVMStructGetTypeAtIndex(LLVMTypeOf(value), i)));
        }
    } else if (value != nullptr) {
        members.push_back(Use(value));
        types.push_back(TypeOf(LLVMTypeOf(value)));
    }
    for (std::size_t i = 0; i < members.size() && i < outputs_.size(); ++i) {
        Id member = members[i];
        if (types[i] != outputs_[i].type) member = spirv_.Value(spv::Op::OpBitcast, outputs_[i].type, {member});
        spirv_.Emit(spv::Op::OpStore, {outputs_[i].variable, member});
    }
    if (default_point_size_ != 0) spirv_.Emit(spv::Op::OpStore, {default_point_size_, spirv_.ConstantFloat(1.0F)});
    spirv_.Emit(spv::Op::OpReturn);
}

Result<Shader> Translate(std::span<const std::byte> bitcode, std::string_view name, const UniformLimits& limits) {
    NIGHTCAP_TRY(module, Module::Parse(bitcode));
    NIGHTCAP_TRY(entry, module.FindEntry(name));
    if (limits.most_blocks != 0) ChooseUniformBlocks(entry, limits);
    Shader shader;
    NIGHTCAP_TRY(spirv, Translator(module, entry).Run());
    shader.entry = std::move(entry.reflection);
    shader.spirv = std::move(spirv);
    return shader;
}

}  // namespace nightcap::air
