// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/vr/device_state.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace nightcap::vr {

Quat Multiply(const Quat& a, const Quat& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Quat Conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }

Vec3 Rotate(const Quat& q, const Vec3& v) {
    const Quat turned = Multiply(Multiply(q, {v.x, v.y, v.z, 0}), Conjugate(q));
    return {turned.x, turned.y, turned.z};
}

Transform Compose(const Transform& outer, const Transform& inner) {
    const Vec3 moved = Rotate(outer.rotation, inner.position);
    return {
        Multiply(outer.rotation, inner.rotation),
        {outer.position.x + moved.x, outer.position.y + moved.y, outer.position.z + moved.z}};
}

Transform Inverse(const Transform& t) {
    const Quat back = Conjugate(t.rotation);
    const Vec3 moved = Rotate(back, t.position);
    return {back, {-moved.x, -moved.y, -moved.z}};
}

Quat AxisAngle(const Vec3& axis, float radians) {
    const float length = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
    if (length == 0) return {};
    const float s = std::sin(radians / 2) / length;
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(radians / 2)};
}

Quat Yaw(const Quat& q) {
    const Vec3 forward = Rotate(q, {0, 0, -1});
    if (std::hypot(forward.x, forward.z) < 1e-4F) return {};
    return AxisAngle({0, 1, 0}, std::atan2(-forward.x, -forward.z));
}

Transform RecenterOrigin(const Transform& head) { return {Yaw(head.rotation), {head.position.x, 0, head.position.z}}; }

StereoFov MirroredFov(const Fov& left, const Fov& right) {
    const float up = std::max(std::tan(left.up), std::tan(right.up));
    const float down = std::max(std::tan(-left.down), std::tan(-right.down));
    const float outer = std::max(std::tan(-left.left), std::tan(right.right));
    const float inner = std::max(std::tan(left.right), std::tan(-right.left));
    StereoFov out;
    out.tangents[0] = up;
    out.tangents[1] = down;
    out.tangents[2] = outer;
    out.tangents[3] = inner;
    out.rendered[0] = {-std::atan(outer), std::atan(inner), std::atan(up), -std::atan(down)};
    out.rendered[1] = {-std::atan(inner), std::atan(outer), std::atan(up), -std::atan(down)};
    return out;
}

namespace {

void Put(ClientPose& out, const Tracked& tracked, const Mapping& mapping, const Quat& turn = {}) {
    out.valid = tracked.valid ? 1 : 0;
    if (!tracked.valid) return;
    const Transform pose = Compose(Inverse(mapping.origin), tracked.pose);
    const Quat rotation = Multiply(pose.rotation, turn);
    out.position[0] = pose.position.x * mapping.world_scale;
    out.position[1] = pose.position.y * mapping.world_scale;
    out.position[2] = pose.position.z * mapping.world_scale;
    out.rotation[0] = rotation.x;
    out.rotation[1] = rotation.y;
    out.rotation[2] = rotation.z;
    out.rotation[3] = rotation.w;
}

float Pressed(bool down) { return down ? 1.0F : 0.0F; }
float Analog(float value) { return std::clamp(value, 0.0F, 1.0F); }
float Stick(float value) { return std::clamp(value, -1.0F, 1.0F); }

struct HandAxes {
    std::size_t click, x, y, trigger, grip, primary, secondary, menu;
};
constexpr HandAxes kHandAxes[2] = {
    {kL3, kLeftStickX, kLeftStickY, kL2, kL1, kButtonX, kButtonY, kStart},
    {kR3, kRightStickX, kRightStickY, kR2, kR1, kButtonA, kButtonB, kSelect},
};

}

void Fill(ClientState& state, const FrameInput& in, const Mapping& mapping, bool first) {
    Put(state.poses[static_cast<std::size_t>(PoseSlot::kHead)], in.head, mapping);
    Put(state.poses[static_cast<std::size_t>(PoseSlot::kFloor)], in.floor, mapping);
    const Quat tilt = AxisAngle({1, 0, 0}, -mapping.hand_pitch_degrees * std::numbers::pi_v<float> / 180);
    Put(state.poses[static_cast<std::size_t>(PoseSlot::kLeftHand)], in.hands[0], mapping, tilt);
    Put(state.poses[static_cast<std::size_t>(PoseSlot::kRightHand)], in.hands[1], mapping, tilt);

    float axes[kAxisCount]{};
    for (std::size_t hand = 0; hand < 2; ++hand) {
        const HandInput& input = in.input[hand];
        if (!input.active) continue;
        const HandAxes& to = kHandAxes[hand];
        axes[to.click] = Pressed(input.stick_click);
        axes[to.x] = Stick(input.stick_x);
        axes[to.y] = Stick(input.stick_y);
        axes[to.trigger] = Analog(input.trigger);
        axes[to.grip] = Analog(input.grip);
        axes[to.primary] = Pressed(input.primary);
        axes[to.secondary] = Pressed(input.secondary);
        axes[to.menu] = Pressed(input.menu);
    }
    std::uint32_t changed = 0;
    for (std::size_t i = 0; i < kAxisCount; ++i) {
        if (first || axes[i] != state.axes[i]) changed |= 1U << i;
        state.axes[i] = axes[i];
    }
    state.changed_mask = changed;
    state.controller_present = in.input[0].active || in.input[1].active ? 1 : 0;

    const float half = in.half_ipd * mapping.world_scale;
    state.eye_offsets[0][0] = -half;
    state.eye_offsets[1][0] = half;
    const float* t = in.fov.tangents;
    const float left_eye[4] = {t[0], t[1], t[2], t[3]};
    const float right_eye[4] = {t[0], t[1], t[3], t[2]};
    std::copy(std::begin(left_eye), std::end(left_eye), state.eye_fov[0]);
    std::copy(std::begin(right_eye), std::end(right_eye), state.eye_fov[1]);
    state.haptics = in.haptics ? 1 : 0;
    state.session = static_cast<std::uint32_t>(in.session);
}

}
