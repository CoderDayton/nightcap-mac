// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <span>
#include <string_view>

#include "patches.h"

namespace nightcap::run {
namespace {

// getVRDevice(VisualEngine*): the emulator at +0x150 when the flag is set and
// its state's valid byte (+0x133) is, else Device(+0x108)->vtable[0x98]().
constexpr std::int16_t kGetVrDevice[] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x48, 0x81, 0xec, 0x38, 0x01, 0x00, 0x00, 0x48, 0x89,
    0xfb, 0x48, 0x8d, 0x05, X,    X,    X,    X,    0x80, 0x38, 0x01, 0x75, 0x4d, 0x4c, 0x8b, 0xb3, 0x50, 0x01,
    0x00, 0x00, 0x4d, 0x85, 0xf6, 0x74, 0x1d, 0x49, 0x8b, 0x06, 0x4c, 0x8d, 0xbd, 0xb0, 0xfe, 0xff, 0xff, 0x4c,
    0x89, 0xff, 0x4c, 0x89, 0xf6, 0xff, 0x50, 0x28, 0x41, 0x80, 0xbf, 0x33, 0x01, 0x00, 0x00, 0x00, 0x75, 0x13,
    0x48, 0x8b, 0xbb, 0x08, 0x01, 0x00, 0x00, 0x48, 0x8b, 0x07, 0xff, 0x90, 0x98, 0x00, 0x00, 0x00};
constexpr std::size_t kGetVrDeviceFlag = 19;

// VisualEngine's ctor makes the 0x228-byte emulator only while the flag is set.
constexpr std::int16_t kEmulatorGate[] = {0x48, 0x8d, 0x05, X,    X,    X,    X,    0x80, 0x38, 0x01, 0x75,
                                          X,    0xbf, 0x28, 0x02, 0x00, 0x00, 0xe8, X,    X,    X,    X,
                                          0x48, 0x89, 0xc3, 0x48, 0x89, 0xc7, 0xbe, X,    X,    X,    X,
                                          0xba, X,    X,    X,    X};
constexpr std::size_t kEmulatorGateJump = 10;

constexpr std::string_view kEmulatorType = "N3RBX8Graphics13DebugDeviceVRE";
constexpr std::size_t kEngineEmulator = 0x150, kEngineDevice = 0x108, kDeviceVrSlot = 0x98;
constexpr std::size_t kEyeFramebuffers = 0x150, kEyeTextures = 0x170, kEyeWidth = 0x190, kEyeHeight = 0x194,
                      kEmulatorDevice = 0x198;
constexpr std::size_t kMtlTexture = 0x68;
constexpr std::int32_t kEmulatorEyeSize = 500;
constexpr std::size_t kVtableSlots = 42;
enum Slot : std::size_t {
  kUpdate = 0x10,
  kHaptic = 0x18,
  kRecenter = 0x20,
  kGetState = 0x28,
  kName = 0x30,
  kType = 0x38,
  kCreateEyeTargets = 0xd0,
};
// ValveIndex: 1 would swap Select and Start, 6 turns on the debug mirror.
constexpr int kDeviceType = 3;

VrDeviceCalls g_calls;
std::mutex g_activate_lock;
std::atomic<std::uintptr_t> g_emulator{0};
bool g_failed = false;
std::array<std::uintptr_t, 2 + kVtableSlots> g_vtable{};

std::mutex g_state_lock;
alignas(8) std::array<unsigned char, kVrStateSize> g_state{};
alignas(8) std::array<unsigned char, kVrStateSize> g_work{};

template <typename T>
T field(std::uintptr_t object, std::size_t offset) {
  return read_at<T>(reinterpret_cast<const void*>(object + offset));
}

void emulator_update(std::uintptr_t) {
  g_calls.update(g_work.data());
  const std::lock_guard guard(g_state_lock);
  g_state = g_work;
}

void emulator_haptic(std::uintptr_t, int hand, float amplitude) { g_calls.haptic(hand, amplitude); }
void emulator_recenter(std::uintptr_t) { g_calls.recenter(); }

void* emulator_state(void* out, std::uintptr_t) {
  const std::lock_guard guard(g_state_lock);
  std::memcpy(out, g_state.data(), g_state.size());
  return out;
}

const char* emulator_name(std::uintptr_t) { return "Nightcap OpenXR"; }
int emulator_type(std::uintptr_t) { return kDeviceType; }

bool is_emulator(std::uintptr_t emulator) {
  const auto vtable = field<std::uintptr_t>(emulator, 0);
  const auto type_info = read_at<std::uintptr_t>(reinterpret_cast<const void*>(vtable - 8));
  if (type_info == 0) return false;
  const auto name = field<std::uintptr_t>(type_info, 8) & ~(std::uintptr_t{1} << 63);
  return name != 0 && std::string_view(reinterpret_cast<const char*>(name)) == kEmulatorType;
}

// Gives this one object a vtable with Nightcap's slots and makes its eye
// targets, which nothing in the client does.
bool activate(std::uintptr_t engine, std::uintptr_t emulator) {
  const std::lock_guard guard(g_activate_lock);
  if (g_emulator.load(std::memory_order_acquire) == emulator) return true;
  if (g_failed) return false;
  const auto fail = [](const char* why) {
    std::fprintf(stderr, "[vr] the client's VR device is not as expected (%s); staying on the desktop\n", why);
    g_failed = true;
    return false;
  };
  if (g_emulator.load(std::memory_order_acquire) != 0) return fail("a second VR device");
  if (!is_emulator(emulator)) return fail("not DebugDeviceVR");
  const auto device = field<std::uintptr_t>(emulator, kEmulatorDevice);
  if (device == 0 || device != field<std::uintptr_t>(engine, kEngineDevice)) return fail("device");
  if (field<std::int32_t>(emulator, kEyeWidth) != kEmulatorEyeSize ||
      field<std::int32_t>(emulator, kEyeHeight) != kEmulatorEyeSize) {
    return fail("eye size");
  }

  const auto vtable = field<std::uintptr_t>(emulator, 0);
  std::memcpy(g_vtable.data(), reinterpret_cast<const void*>(vtable - 16), sizeof g_vtable);
  std::uintptr_t* slots = g_vtable.data() + 2;
  slots[kUpdate / 8] = reinterpret_cast<std::uintptr_t>(&emulator_update);
  slots[kHaptic / 8] = reinterpret_cast<std::uintptr_t>(&emulator_haptic);
  slots[kRecenter / 8] = reinterpret_cast<std::uintptr_t>(&emulator_recenter);
  slots[kGetState / 8] = reinterpret_cast<std::uintptr_t>(&emulator_state);
  slots[kName / 8] = reinterpret_cast<std::uintptr_t>(&emulator_name);
  slots[kType / 8] = reinterpret_cast<std::uintptr_t>(&emulator_type);

  std::uint32_t width = 0, height = 0;
  g_calls.eye_size(&width, &height);
  std::memcpy(reinterpret_cast<void*>(emulator + kEyeWidth), &width, sizeof width);
  std::memcpy(reinterpret_cast<void*>(emulator + kEyeHeight), &height, sizeof height);
  using CreateEyeTargets = void (*)(std::uintptr_t, std::uintptr_t);
  reinterpret_cast<CreateEyeTargets>(read_at<std::uintptr_t>(reinterpret_cast<const void*>(vtable + kCreateEyeTargets)))(
      emulator, device);
  for (std::size_t eye = 0; eye < 2; ++eye) {
    if (field<std::uintptr_t>(emulator, kEyeFramebuffers + eye * 16) == 0) return fail("no eye targets");
  }
  const auto ours = reinterpret_cast<std::uintptr_t>(slots);
  std::memcpy(reinterpret_cast<void*>(emulator), &ours, sizeof ours);
  g_emulator.store(emulator, std::memory_order_release);
  std::fprintf(stderr, "[vr] client VR device on, eyes %ux%u\n", width, height);
  return true;
}

std::uintptr_t get_vr_device(std::uintptr_t engine) {
  const auto emulator = field<std::uintptr_t>(engine, kEngineEmulator);
  if (emulator != 0 && g_calls.active() && activate(engine, emulator)) return emulator;
  const auto device = field<std::uintptr_t>(engine, kEngineDevice);
  using VrOf = std::uintptr_t (*)(std::uintptr_t);
  return reinterpret_cast<VrOf>(field<std::uintptr_t>(field<std::uintptr_t>(device, 0), kDeviceVrSlot))(device);
}

}

std::optional<VrSites> locate_vr(std::span<unsigned char> text) {
  const std::optional<std::size_t> get = find_unique(text, kGetVrDevice);
  const std::optional<std::size_t> gate = find_unique(text, kEmulatorGate);
  if (!get || !gate) return std::nullopt;
  VrSites sites{text.data() + *get, text.data() + *gate + kEmulatorGateJump};
  // Both read DebugEnableVREmulator.
  if (rel32_target(sites.get_device + kGetVrDeviceFlag, 3, 7) != rel32_target(text.data() + *gate, 3, 7)) {
    return std::nullopt;
  }
  return sites;
}

bool install_vr_patches(std::uintptr_t header_address, const VrDeviceCalls& calls) {
  PatchLog log("VR");
  const std::optional<VrSites> sites = locate_vr(text_section(header_address));
  log.searched();
  if (!sites) {
    log.skipped("staying on the desktop");
    return false;
  }
  g_calls = calls;
  constexpr std::array<unsigned char, 2> kNop2 = {0x66, 0x90};
  const std::array<unsigned char, 2> gate = {sites->emulator_gate[0], sites->emulator_gate[1]};
  if (!write_code(sites->emulator_gate, kNop2)) {
    log.skipped("staying on the desktop");
    return false;
  }
  if (log.jump(sites->get_device, reinterpret_cast<const void*>(&get_vr_device))) return true;
  write_code(sites->emulator_gate, gate);
  return false;
}

bool vr_eye_textures(void* (&textures)[2]) {
  const std::uintptr_t emulator = g_emulator.load(std::memory_order_acquire);
  if (emulator == 0) return false;
  for (std::size_t eye = 0; eye < 2; ++eye) {
    const auto texture = field<std::uintptr_t>(emulator, kEyeTextures + eye * 16);
    if (texture == 0) return false;
    textures[eye] = field<void*>(texture, kMtlTexture);
    if (textures[eye] == nullptr) return false;
  }
  return true;
}

}
