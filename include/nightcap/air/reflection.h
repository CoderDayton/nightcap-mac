// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_AIR_REFLECTION_H_
#define NIGHTCAP_AIR_REFLECTION_H_

#include <cstdint>
#include <string>
#include <vector>

#include "nightcap/air/metallib.h"

namespace nightcap::air {

enum class Interpolation { kPerspective, kCentroid, kNoPerspective, kFlat };
enum class Access { kSample, kRead, kWrite, kReadWrite };
// A texture the shader may write is a storage image; the rest are sampled.
inline bool IsStorage(Access access) { return access == Access::kWrite || access == Access::kReadWrite; }
enum class TextureShape { k2D, k2DArray, k2DMultisample, k3D, kCube };
enum class Scalar { kFloat, kInt, kUint, kBool };

// One parameter of an entry point, in the function's parameter order.
struct Argument {
    enum class Kind {
        kVertexInput,
        kFragmentInput,
        kBuffer,
        kTexture,
        kSampler,
        kPosition,
        kFrontFacing,
        kInstanceId,
        kVertexId,
        kThreadPositionInGrid,
        kThreadPositionInThreadgroup,
        kThreadIndexInThreadgroup,
    };
    Kind kind = Kind::kVertexInput;
    // The vertex attribute, the varying's `locn` number, or the Metal buffer,
    // texture or sampler slot. Unused by the built-in kinds.
    std::uint32_t index = 0;
    Interpolation interpolation = Interpolation::kPerspective;
    Access access = Access::kSample;
    TextureShape shape = TextureShape::k2D;
    Scalar texel = Scalar::kFloat;
    std::uint32_t buffer_size = 0;
    // A buffer the shader reads as a uniform buffer: see UniformLimits.
    bool uniform = false;
    std::string type_name;
    std::string name;
};

struct Output {
    enum class Kind { kVarying, kPosition, kPointSize, kRenderTarget, kDepth };
    Kind kind = Kind::kVarying;
    std::uint32_t index = 0;
    std::string type_name;
    std::string name;
};

struct EntryPoint {
    Stage stage = Stage::kVertex;
    std::string name;
    std::vector<Argument> arguments;
    std::vector<Output> outputs;
};

}

#endif
