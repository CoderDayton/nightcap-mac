// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPSCALE_CAMERA_H_
#define NIGHTCAP_UPSCALE_CAMERA_H_

#include <array>
#include <cstdint>
#include <optional>

namespace nightcap::upscale {

// Row-major: element (row, column) is at row * 4 + column.
using Matrix = std::array<float, 16>;
using Vector3 = std::array<float, 3>;

// The client's camera as its shaders' Globals hold it: clip row k is
// dot(view_projection row k, position), with reverse-Z depth.
struct Camera {
    // Without jitter, which is kept apart, in render pixels.
    Matrix view_projection{};
    Vector3 position{};
    std::array<float, 2> jitter{};
};

// FSR 2's sequence length, 8 x (display / render)^2: 17 at 67%.
std::uint32_t JitterPhases(std::uint32_t render_width, std::uint32_t display_width);

// Offset `n` of a Halton (2, 3) sequence of `phases` (> 0), in render pixels
// in [-0.5, 0.5), x right and y down: the image moves by it.
std::array<float, 2> JitterAt(std::uint32_t n, std::uint32_t phases);

struct Reprojection {
    std::array<float, 16> clip_to_previous_columns{};
    float tan_half_fov_x = 1.0F;
    std::array<float, 2> jitter{};
    bool reset = true;
    bool same_camera = false;
};

std::optional<Matrix> Inverse(const Matrix& m);
Matrix Multiply(const Matrix& a, const Matrix& b);

// True when the camera's position projects to w = 0, so the matrix takes
// world positions; false when positions are relative to the camera.
bool TakesWorldPositions(const Camera& camera);

class CameraHistory {
public:
    // History starts over after a jump of more than this many studs.
    static constexpr float kCutDistance = 64.0F;

    Reprojection Next(const Camera& now);
    // The camera Next compares with.
    const std::optional<Camera>& last() const { return last_; }
    void Forget() { last_.reset(); }

private:
    std::optional<Camera> last_;
};

}

#endif
