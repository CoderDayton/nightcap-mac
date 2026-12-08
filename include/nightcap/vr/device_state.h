// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_VR_DEVICE_STATE_H_
#define NIGHTCAP_VR_DEVICE_STATE_H_

#include <array>
#include <cstddef>
#include <cstdint>

namespace nightcap::vr {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};

struct Transform {
    Quat rotation;
    Vec3 position;
};

Quat Multiply(const Quat& a, const Quat& b);
Quat Conjugate(const Quat& q);
Vec3 Rotate(const Quat& q, const Vec3& v);
Transform Compose(const Transform& outer, const Transform& inner);
Transform Inverse(const Transform& t);
Quat AxisAngle(const Vec3& axis, float radians);
Quat Yaw(const Quat& q);

// The client's per-frame VR state, as RBX::Graphics::DeviceVR's getState
// copies it out. Positions in meters, Y up, -Z forward, like OpenXR.
struct ClientPose {
    std::uint8_t valid = 0;
    std::uint8_t pad[3]{};
    float position[3]{};
    float rotation[4]{0, 0, 0, 1};
};
static_assert(sizeof(ClientPose) == 0x20);

enum class PoseSlot : std::size_t { kHead = 0, kFloor = 1, kLeftHand = 2, kRightHand = 3 };

inline constexpr std::size_t kAxisCount = 28;

enum Axis : std::size_t {
    kL3 = 0,
    kLeftStickX = 1,
    kLeftStickY = 2,
    kL2 = 3,
    kL1 = 4,
    kR3 = 9,
    kRightStickX = 10,
    kRightStickY = 11,
    kR2 = 12,
    kR1 = 13,
    kDPadUp = 18,
    kDPadDown = 19,
    kDPadLeft = 20,
    kDPadRight = 21,
    kButtonA = 22,
    kButtonB = 23,
    kButtonX = 24,
    kButtonY = 25,
    kSelect = 26,
    kStart = 27,
};

enum class ClientSession : std::uint32_t { kIdle = 0, kVisible = 1, kFocused = 2, kStopping = 3 };

struct ClientState {
    ClientPose poses[4];
    std::uint8_t controller_present = 0;
    std::uint8_t pad0[3]{};
    std::uint32_t changed_mask = 0;
    float axes[kAxisCount]{};
    float eye_offsets[2][3]{};
    // Tangents, {up, down, left, right}, each positive.
    float eye_fov[2][4]{};
    std::uint8_t targets_ready = 0;
    std::uint8_t pad1 = 0;
    std::uint8_t haptics = 0;
    std::uint8_t valid = 0;
    std::uint32_t session = 0;
};
static_assert(sizeof(ClientState) == 0x138);
static_assert(offsetof(ClientState, controller_present) == 0x80);
static_assert(offsetof(ClientState, changed_mask) == 0x84);
static_assert(offsetof(ClientState, axes) == 0x88);
static_assert(offsetof(ClientState, eye_offsets) == 0xf8);
static_assert(offsetof(ClientState, eye_fov) == 0x110);
static_assert(offsetof(ClientState, targets_ready) == 0x130);
static_assert(offsetof(ClientState, haptics) == 0x132);
static_assert(offsetof(ClientState, valid) == 0x133);
static_assert(offsetof(ClientState, session) == 0x134);

// OpenXR's view field of view, in radians: left and down are negative.
struct Fov {
    float left = 0, right = 0, up = 0, down = 0;
};

struct StereoFov {
    float tangents[4]{};
    Fov rendered[2];
};

StereoFov MirroredFov(const Fov& left, const Fov& right);

struct HandInput {
    bool active = false;
    float trigger = 0, grip = 0;
    float stick_x = 0, stick_y = 0;
    bool stick_click = false;
    bool primary = false, secondary = false;
    bool menu = false;
};

struct Tracked {
    bool valid = false;
    Transform pose;
};

struct FrameInput {
    Tracked head;
    Tracked floor;
    Tracked hands[2];
    HandInput input[2];
    // Half the distance between the eyes, in meters.
    float half_ipd = 0.032F;
    StereoFov fov;
    ClientSession session = ClientSession::kIdle;
    bool haptics = false;
};

struct Mapping {
    float hand_pitch_degrees = 0;
    float world_scale = 1;
    Transform origin;
};

// Writes `in` into `state`, setting a changed bit for every axis that is not
// what `state` held before. The first fill marks every axis changed.
void Fill(ClientState& state, const FrameInput& in, const Mapping& mapping, bool first);

// Where a recenter puts the origin: under the head, facing where it faces.
Transform RecenterOrigin(const Transform& head);

}

#endif
