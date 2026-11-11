// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <cstdint>

#include "foundation/fnd.h"
#include "nightcap/darwin/forcefeedback.h"
#include "registry.h"

namespace nightcap::darwin {

void ensure_foundation_defined();

namespace {

constexpr auto kInvalidParam = static_cast<std::int32_t>(0x80000003), kNoInterface = static_cast<std::int32_t>(0x80000004);

// The client's SDL asks this of each IOHID joystick service and treats non-zero as "no rumble". No device or effect
// can exist after that answer, so every handle the other calls receive is invalid.
std::int32_t is_force_feedback(std::uint32_t) { return kNoInterface; }

std::int32_t create_device(std::uint32_t, void** device) {
  if (device == nullptr) return kInvalidParam;
  *device = nullptr;
  return kNoInterface;
}
std::int32_t release_device(void*) { return kInvalidParam; }
std::int32_t create_effect(void*, const void*, const void*, void** effect) {
  if (effect != nullptr) *effect = nullptr;
  return kInvalidParam;
}
std::int32_t release_effect(void*, void*) { return kInvalidParam; }
std::int32_t capabilities(void*, void*) { return kInvalidParam; }
std::int32_t get_property(void*, std::uint32_t, void*, std::uint32_t) { return kInvalidParam; }
std::int32_t set_property(void*, std::uint32_t, const void*) { return kInvalidParam; }
std::int32_t send_command(void*, std::uint32_t) { return kInvalidParam; }
std::int32_t effect_status(void*, std::uint32_t* status) {
  if (status != nullptr) *status = 0;
  return kInvalidParam;
}
std::int32_t effect_set_parameters(void*, const void*, std::uint32_t) { return kInvalidParam; }
std::int32_t effect_start(void*, std::uint32_t, std::uint32_t) { return kInvalidParam; }
std::int32_t effect_stop(void*) { return kInvalidParam; }

fnd::Id default_device() { return nullptr; }
fnd::Id copy_all_devices() { return fnd::new_array({}); }

}  // namespace

loader::HostLibrary make_forcefeedback() {
  loader::HostLibrary library{std::string(kForceFeedbackInstallName)};
  define(library, "_FFIsForceFeedback", &is_force_feedback);
  define(library, "_FFCreateDevice", &create_device);
  define(library, "_FFReleaseDevice", &release_device);
  define(library, "_FFDeviceCreateEffect", &create_effect);
  define(library, "_FFDeviceReleaseEffect", &release_effect);
  define(library, "_FFDeviceGetForceFeedbackCapabilities", &capabilities);
  define(library, "_FFDeviceGetForceFeedbackProperty", &get_property);
  define(library, "_FFDeviceSetForceFeedbackProperty", &set_property);
  define(library, "_FFDeviceSendForceFeedbackCommand", &send_command);
  define(library, "_FFEffectGetEffectStatus", &effect_status);
  define(library, "_FFEffectSetParameters", &effect_set_parameters);
  define(library, "_FFEffectStart", &effect_start);
  define(library, "_FFEffectStop", &effect_stop);
  return library;
}

loader::HostLibrary make_metal() {
  ensure_foundation_defined();
  loader::HostLibrary library{std::string(kMetalInstallName)};
  define(library, "_MTLCreateSystemDefaultDevice", &default_device);
  define(library, "_MTLCopyAllDevices", &copy_all_devices);
  return library;
}

}  // namespace nightcap::darwin
