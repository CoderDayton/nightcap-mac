// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/camera.h"

#include <cmath>

namespace nightcap::upscale {

namespace {

float At(const Matrix& m, int row, int column) { return m[static_cast<std::size_t>(row * 4 + column)]; }

Matrix Translation(const Vector3& by) { return {1, 0, 0, by[0], 0, 1, 0, by[1], 0, 0, 1, by[2], 0, 0, 0, 1}; }

// SGSR 2 reads 0-near 1-far depth; the client's is the other way round.
constexpr Matrix kFlipDepth = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 1, 0, 0, 0, 1};

float Distance(const Vector3& a, const Vector3& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

float Halton(std::uint32_t index, std::uint32_t base) {
    float out = 0.0F;
    float fraction = 1.0F;
    for (; index > 0; index /= base) {
        fraction /= static_cast<float>(base);
        out += fraction * static_cast<float>(index % base);
    }
    return out;
}

}  // namespace

std::uint32_t JitterPhases(std::uint32_t render_width, std::uint32_t display_width) {
    if (render_width == 0) return 0;
    const double ratio = static_cast<double>(display_width) / render_width;
    return static_cast<std::uint32_t>(8.0 * ratio * ratio);
}

std::array<float, 2> JitterAt(std::uint32_t n, std::uint32_t phases) {
    const std::uint32_t index = n % phases + 1;
    return {Halton(index, 2) - 0.5F, Halton(index, 3) - 0.5F};
}

Matrix Multiply(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            float sum = 0.0F;
            for (int k = 0; k < 4; ++k) sum += At(a, row, k) * At(b, k, column);
            out[static_cast<std::size_t>(row * 4 + column)] = sum;
        }
    }
    return out;
}

std::optional<Matrix> Inverse(const Matrix& m) {
    // Gauss-Jordan with partial pivoting, in double for the far plane's sake.
    double work[4][8]{};
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) work[row][column] = At(m, row, column);
        work[row][4 + row] = 1.0;
    }
    for (int column = 0; column < 4; ++column) {
        int pivot = column;
        for (int row = column + 1; row < 4; ++row) {
            if (std::abs(work[row][column]) > std::abs(work[pivot][column])) pivot = row;
        }
        if (std::abs(work[pivot][column]) < 1e-12) return std::nullopt;
        for (int k = 0; k < 8; ++k) std::swap(work[column][k], work[pivot][k]);
        const double scale = 1.0 / work[column][column];
        for (int k = 0; k < 8; ++k) work[column][k] *= scale;
        for (int row = 0; row < 4; ++row) {
            if (row == column) continue;
            const double factor = work[row][column];
            for (int k = 0; k < 8; ++k) work[row][k] -= factor * work[column][k];
        }
    }
    Matrix out{};
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            out[static_cast<std::size_t>(row * 4 + column)] = static_cast<float>(work[row][4 + column]);
        }
    }
    return out;
}

bool TakesWorldPositions(const Camera& camera) {
    const Matrix& m = camera.view_projection;
    const Vector3& p = camera.position;
    const float at_camera = At(m, 3, 0) * p[0] + At(m, 3, 1) * p[1] + At(m, 3, 2) * p[2] + At(m, 3, 3);
    return std::abs(at_camera) <= std::abs(At(m, 3, 3));
}

Reprojection CameraHistory::Next(const Camera& now) {
    Reprojection out;
    const Matrix& m = now.view_projection;
    const float row0 = std::hypot(At(m, 0, 0), At(m, 0, 1), At(m, 0, 2));
    if (row0 > 0.0F) out.tan_half_fov_x = 1.0F / row0;
    out.jitter = now.jitter;
    const std::optional<Matrix> inverse = Inverse(m);
    const bool jumped = last_ && Distance(last_->position, now.position) > kCutDistance;
    if (!last_ || !inverse || jumped) {
        last_ = now;
        out.reset = true;
        for (int i = 0; i < 4; ++i) out.clip_to_previous_columns[static_cast<std::size_t>(i * 5)] = 1.0F;
        return out;
    }
    Matrix to_previous = last_->view_projection;
    if (!TakesWorldPositions(now)) {
        const Vector3 moved{
            now.position[0] - last_->position[0], now.position[1] - last_->position[1],
            now.position[2] - last_->position[2]};
        to_previous = Multiply(to_previous, Translation(moved));
    }
    const Matrix clip_to_previous = Multiply(Multiply(to_previous, *inverse), kFlipDepth);
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            out.clip_to_previous_columns[static_cast<std::size_t>(column * 4 + row)] =
                At(clip_to_previous, row, column);
        }
    }
    out.reset = false;
    out.same_camera = last_->view_projection == now.view_projection && last_->position == now.position;
    last_ = now;
    return out;
}

}
