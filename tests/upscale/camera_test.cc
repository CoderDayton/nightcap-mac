// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/upscale/camera.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>

namespace nightcap::upscale {
namespace {

// A reverse-Z perspective camera at `eye` looking down -z, turned `yaw`
// radians about y. `relative` leaves the translation out, as for positions
// already taken relative to the camera.
Camera Make(Vector3 eye, float yaw, bool relative = false) {
    const float near = 0.1F, focal = 1.0F / std::tan(0.6F), aspect = 2.0F;
    const Matrix projection = {focal / aspect, 0, 0, 0, 0, focal, 0, 0, 0, 0, 0, near, 0, 0, -1, 0};
    const float c = std::cos(yaw), s = std::sin(yaw);
    const Matrix rotation = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
    const Matrix to_eye = {1, 0, 0, -eye[0], 0, 1, 0, -eye[1], 0, 0, 1, -eye[2], 0, 0, 0, 1};
    return {Multiply(projection, relative ? rotation : Multiply(rotation, to_eye)), eye};
}

std::array<float, 4> Project(const Camera& camera, Vector3 world) {
    const Vector3 p =
        TakesWorldPositions(camera)
            ? world
            : Vector3{world[0] - camera.position[0], world[1] - camera.position[1], world[2] - camera.position[2]};
    std::array<float, 4> clip{};
    for (int row = 0; row < 4; ++row) {
        const float* r = &camera.view_projection[static_cast<std::size_t>(row * 4)];
        clip[static_cast<std::size_t>(row)] = r[0] * p[0] + r[1] * p[1] + r[2] * p[2] + r[3];
    }
    return clip;
}

std::array<float, 2> Reproject(const Reprojection& r, const Camera& now, Vector3 world) {
    const std::array<float, 4> clip = Project(now, world);
    const float x = clip[0] / clip[3], y = clip[1] / clip[3], depth = 1.0F - clip[2] / clip[3];
    const auto& c = r.clip_to_previous_columns;
    std::array<float, 4> previous{};
    for (std::size_t row = 0; row < 4; ++row)
        previous[row] = c[12 + row] + c[8 + row] * depth + c[4 + row] * y + c[row] * x;
    return {previous[0] / previous[3], previous[1] / previous[3]};
}

void ExpectReprojects(bool relative) {
    const Camera before = Make({1, 2, 3}, 0.2F, relative);
    const Camera after = Make({1.5F, 2.1F, 2.6F}, 0.27F, relative);
    CameraHistory history;
    EXPECT_TRUE(history.Next(before).reset);
    const Reprojection r = history.Next(after);
    ASSERT_FALSE(r.reset);
    for (const Vector3 world : {Vector3{0, 0, -5}, Vector3{3, 1, -12}, Vector3{-2, 4, -40}}) {
        const std::array<float, 4> was = Project(before, world);
        const std::array<float, 2> got = Reproject(r, after, world);
        EXPECT_NEAR(got[0], was[0] / was[3], 1e-3F);
        EXPECT_NEAR(got[1], was[1] / was[3], 1e-3F);
    }
}

TEST(CameraHistory, ReprojectsWorldPositionsToLastFrame) { ExpectReprojects(false); }

TEST(CameraHistory, ReprojectsCameraRelativePositionsToLastFrame) { ExpectReprojects(true); }

TEST(CameraHistory, TellsWorldMatricesFromCameraRelativeOnes) {
    EXPECT_TRUE(TakesWorldPositions(Make({10, 5, -3}, 0.4F)));
    EXPECT_FALSE(TakesWorldPositions(Make({10, 5, -3}, 0.4F, true)));
}

TEST(CameraHistory, StartsOverAfterATeleport) {
    CameraHistory history;
    history.Next(Make({0, 0, 0}, 0));
    EXPECT_FALSE(history.Next(Make({1, 0, 0}, 0)).reset);
    EXPECT_TRUE(history.Next(Make({500, 0, 0}, 0)).reset);
}

TEST(CameraHistory, KnowsAStillCameraAndItsFieldOfView) {
    CameraHistory history;
    history.Next(Make({0, 0, 0}, 0));
    const Reprojection still = history.Next(Make({0, 0, 0}, 0));
    EXPECT_TRUE(still.same_camera);
    EXPECT_NEAR(still.tan_half_fov_x, std::tan(0.6F) * 2.0F, 1e-4F);
}

}
}
