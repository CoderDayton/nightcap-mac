// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/vr/device_state.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <numbers>

namespace nightcap::vr {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

float Degrees(float radians) { return radians * 180 / kPi; }

Transform At(float x, float y, float z, const Quat& rotation = {}) { return {rotation, {x, y, z}}; }

FrameInput Standing() {
    FrameInput in;
    in.head = {true, At(0.1F, 1.7F, -0.2F)};
    in.floor = {true, {}};
    in.hands[0] = {true, At(-0.3F, 1.2F, -0.4F)};
    in.hands[1] = {true, At(0.3F, 1.2F, -0.4F)};
    in.input[0].active = true;
    in.input[1].active = true;
    in.half_ipd = 0.032F;
    in.fov = MirroredFov({-0.8F, 0.7F, 0.75F, -0.85F}, {-0.7F, 0.8F, 0.75F, -0.85F});
    in.session = ClientSession::kFocused;
    in.haptics = true;
    return in;
}

TEST(VrDeviceStateTest, PosesLandWhereTheClientReadsThemInMeters) {
    ClientState state;
    Fill(state, Standing(), {}, true);
    const ClientPose& head = state.poses[static_cast<std::size_t>(PoseSlot::kHead)];
    EXPECT_EQ(head.valid, 1);
    EXPECT_FLOAT_EQ(head.position[0], 0.1F);
    EXPECT_FLOAT_EQ(head.position[1], 1.7F);
    EXPECT_FLOAT_EQ(head.position[2], -0.2F);
    EXPECT_FLOAT_EQ(head.rotation[3], 1);

    const auto* bytes = reinterpret_cast<const unsigned char*>(&state);
    float right_hand_x = 0;
    std::memcpy(&right_hand_x, bytes + 0x60 + 4, sizeof right_hand_x);
    EXPECT_FLOAT_EQ(right_hand_x, 0.3F);
    EXPECT_EQ(bytes[0x133], 0);
    EXPECT_EQ(bytes[0x132], 1);
    EXPECT_EQ(state.session, 2U);
}

TEST(VrDeviceStateTest, AnInvalidPoseIsMarkedAndLeftAlone) {
    ClientState state;
    FrameInput in = Standing();
    Fill(state, in, {}, true);
    in.hands[1].valid = false;
    in.hands[1].pose = At(9, 9, 9);
    Fill(state, in, {}, false);
    const ClientPose& hand = state.poses[static_cast<std::size_t>(PoseSlot::kRightHand)];
    EXPECT_EQ(hand.valid, 0);
    EXPECT_FLOAT_EQ(hand.position[0], 0.3F);
}

TEST(VrDeviceStateTest, WorldScaleScalesPositionsAndEyeSeparation) {
    ClientState state;
    Mapping mapping;
    mapping.world_scale = 2;
    Fill(state, Standing(), mapping, true);
    EXPECT_FLOAT_EQ(state.poses[0].position[1], 3.4F);
    EXPECT_FLOAT_EQ(state.eye_offsets[0][0], -0.064F);
    EXPECT_FLOAT_EQ(state.eye_offsets[1][0], 0.064F);
}

TEST(VrDeviceStateTest, MirroredFovCoversBothEyesAndReportsWhatIsDrawn) {
    const Fov left{-0.9F, 0.6F, 0.7F, -0.8F};
    const Fov right{-0.65F, 0.95F, 0.75F, -0.7F};
    const StereoFov fov = MirroredFov(left, right);
    EXPECT_FLOAT_EQ(fov.tangents[0], std::tan(0.75F));
    EXPECT_FLOAT_EQ(fov.tangents[1], std::tan(0.8F));
    EXPECT_FLOAT_EQ(fov.tangents[2], std::tan(0.95F));
    EXPECT_FLOAT_EQ(fov.tangents[3], std::tan(0.65F));
    for (const Fov& eye : fov.rendered) {
        EXPECT_NEAR(eye.up, 0.75F, 1e-5F);
        EXPECT_NEAR(eye.down, -0.8F, 1e-5F);
    }
    EXPECT_NEAR(fov.rendered[0].left, -0.95F, 1e-5F);
    EXPECT_NEAR(fov.rendered[0].right, 0.65F, 1e-5F);
    EXPECT_NEAR(fov.rendered[1].left, -0.65F, 1e-5F);
    EXPECT_NEAR(fov.rendered[1].right, 0.95F, 1e-5F);
    EXPECT_LE(fov.rendered[0].left, left.left);
    EXPECT_GE(fov.rendered[1].right, right.right);

    ClientState state;
    FrameInput in = Standing();
    in.fov = fov;
    Fill(state, in, {}, true);
    EXPECT_FLOAT_EQ(state.eye_fov[0][2], fov.tangents[2]);
    EXPECT_FLOAT_EQ(state.eye_fov[1][2], fov.tangents[3]);
    EXPECT_FLOAT_EQ(state.eye_fov[1][3], fov.tangents[2]);
}

TEST(VrDeviceStateTest, ControllersMapToRobloxAxesAndMarkOnlyWhatChanged) {
    ClientState state;
    FrameInput in = Standing();
    Fill(state, in, {}, true);
    EXPECT_EQ(state.changed_mask, (1U << kAxisCount) - 1);
    EXPECT_EQ(state.controller_present, 1);

    in.input[1].trigger = 0.4F;
    in.input[1].primary = true;
    in.input[0].stick_x = -2;
    in.input[0].menu = true;
    Fill(state, in, {}, false);
    EXPECT_EQ(state.changed_mask, (1U << kR2) | (1U << kButtonA) | (1U << kLeftStickX) | (1U << kStart));
    EXPECT_FLOAT_EQ(state.axes[kR2], 0.4F);
    EXPECT_FLOAT_EQ(state.axes[kButtonA], 1);
    EXPECT_FLOAT_EQ(state.axes[kLeftStickX], -1);

    Fill(state, in, {}, false);
    EXPECT_EQ(state.changed_mask, 0U);

    in.input[0].active = false;
    in.input[1].active = false;
    Fill(state, in, {}, false);
    EXPECT_EQ(state.controller_present, 0);
    EXPECT_FLOAT_EQ(state.axes[kButtonA], 0);
}

TEST(VrDeviceStateTest, HandPitchTiltsHandsButNotTheHead) {
    ClientState state;
    Mapping mapping;
    mapping.hand_pitch_degrees = 30;
    Fill(state, Standing(), mapping, true);
    const ClientPose& hand = state.poses[static_cast<std::size_t>(PoseSlot::kLeftHand)];
    const Quat q{hand.rotation[0], hand.rotation[1], hand.rotation[2], hand.rotation[3]};
    const Vec3 forward = Rotate(q, {0, 0, -1});
    EXPECT_NEAR(Degrees(std::atan2(forward.y, -forward.z)), -30, 1e-3F);
    EXPECT_FLOAT_EQ(state.poses[0].rotation[3], 1);
}

TEST(VrDeviceStateTest, RecenterPutsTheHeadAtTheOriginFacingForward) {
    const Quat turned = Multiply(AxisAngle({0, 1, 0}, kPi / 2), AxisAngle({1, 0, 0}, 0.3F));
    const Transform head = At(1.5F, 1.6F, -2, turned);
    Mapping mapping;
    mapping.origin = RecenterOrigin(head);
    ClientState state;
    FrameInput in = Standing();
    in.head.pose = head;
    Fill(state, in, mapping, true);
    const ClientPose& out = state.poses[0];
    EXPECT_NEAR(out.position[0], 0, 1e-5F);
    EXPECT_NEAR(out.position[1], 1.6F, 1e-5F);
    EXPECT_NEAR(out.position[2], 0, 1e-5F);
    const Vec3 forward = Rotate({out.rotation[0], out.rotation[1], out.rotation[2], out.rotation[3]}, {0, 0, -1});
    EXPECT_NEAR(forward.x, 0, 1e-5F);
    EXPECT_NEAR(Degrees(std::atan2(forward.y, -forward.z)), Degrees(0.3F), 1e-3F);
}

TEST(VrDeviceStateTest, TransformsInvertAndCompose) {
    const Transform t = At(1, 2, 3, AxisAngle({0.3F, 1, -0.2F}, 1.1F));
    const Transform back = Compose(Inverse(t), t);
    EXPECT_NEAR(back.position.x, 0, 1e-5F);
    EXPECT_NEAR(back.position.y, 0, 1e-5F);
    EXPECT_NEAR(back.position.z, 0, 1e-5F);
    EXPECT_NEAR(std::abs(back.rotation.w), 1, 1e-5F);
    EXPECT_EQ(Yaw(AxisAngle({1, 0, 0}, kPi / 2)).w, 1);
}

}
}
