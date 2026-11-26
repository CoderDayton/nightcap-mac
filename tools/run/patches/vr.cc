// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <sys/mman.h>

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
// Newer builds insert up to 3 slots before the eye-target slot (26 + shift),
// moving it and everything after it.
constexpr std::size_t kVtableSlots = 42, kMaxSlotShift = 3, kEyeTargetIndex = 26;
// End-frame (28 + shift): DeviceMtl's present calls it with its frame before
// committing the frame's command buffer, which it holds at +0x28. In VR the
// client draws no window, so the eyes go to the headset from here.
constexpr std::size_t kEndFrameIndex = 28, kFrameCommands = 0x28;
enum Slot : std::size_t {
  kUpdate = 0x10,
  kHaptic = 0x18,
  kRecenter = 0x20,
  kGetState = 0x28,
  kName = 0x30,
  kType = 0x38,
};
// The eye-target function writes the valid, controller and ready bytes first.
// Builds move its slot, so it is found by this, within the function's own
// bytes: a neighbouring stub's window runs into it.
constexpr unsigned char kSetsValid[] = {0x88, 0x8f, 0x47, 0x01, 0x00, 0x00, 0x88, 0x8f,
                                        0x94, 0x00, 0x00, 0x00, 0x88, 0x8f, 0x44, 0x01};
constexpr std::size_t kEyeTargetScan = 0x30;
constexpr unsigned char kPopRet[] = {0x5d, 0xc3};
// DeviceMtl::getVR (device slot 0x98) names the fields its present reads for
// the VR device: mov rcx,[rdi+device]; xor eax,eax; test rcx,rcx; je;
// cmp byte [rdi+enabled],0. They moved by 8 between builds.
constexpr std::int16_t kDeviceGetVr[] = {0x55, 0x48, 0x89, 0xe5, 0x48, 0x8b, 0x8f, X,    X,    X,    X,    0x31, 0xc0,
                                         0x48, 0x85, 0xc9, 0x74, X,    0x80, 0xbf, X,    X,    X,    X,    0x00};
constexpr std::size_t kGetVrDeviceField = 7, kGetVrEnabledField = 20;
constexpr std::size_t kDeletingDestructor = 1;
// ValveIndex: 1 would swap Select and Start, 6 turns on the debug mirror.
constexpr int kDeviceType = 3;

// lea rsi, function; lea rcx, name: the middle of IsVRAppBuild's registration.
constexpr unsigned char kLeaRsi[] = {0x48, 0x8d, 0x35}, kLeaRcx[] = {0x48, 0x8d, 0x0d};
constexpr unsigned char kReturnsFalse[] = {0x55, 0x48, 0x89, 0xe5, 0x31, 0xc0, 0x5d, 0xc3};
// lea rdi, [rbp+disp8]; call find(map, &name); test rax, rax; je; mov byte [rax+0x10], 1.
constexpr std::int16_t kExtraAllowed[] = {0x48, 0x8d, 0x7d, X,    0xe8, X,    X,    X,    X,    0x48, 0x85,
                                          0xc0, 0x74, 0x04, 0xc6, 0x40, 0x10, 0x01, 0x4c, 0x89, 0xeb};
constexpr std::size_t kExtraAllowedCall = 4, kCallSize = 5, kEntryAllowed = 0x10;

// The client's string views are {data, size}, unlike this library's.
struct GuestView {
  const char* data;
  std::size_t size;
};
using FindFlag = unsigned char* (*)(void* map, const GuestView* name);
FindFlag g_find_flag = nullptr;
std::vector<std::string_view> g_allowed_flags;

VrDeviceCalls g_calls;
std::mutex g_activate_lock;
std::atomic<std::uintptr_t> g_emulator{0};
// The graphics device that holds the emulator, and its VR-enabled byte.
std::atomic<std::uintptr_t> g_device{0};
std::atomic<unsigned char*> g_device_on{nullptr};
std::uint32_t g_vr_field = 0;
std::atomic<bool> g_emulator_deleted{false};
bool g_failed = false;
std::uintptr_t g_class_vtable = 0;
std::array<std::uintptr_t, 2 + kVtableSlots + kMaxSlotShift> g_vtable{};
std::size_t g_eye_target_slot = 0;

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
// VisualEngine and DeviceMtl both delete their VR device; it is left to exit,
// as either may still use it.
void emulator_delete(std::uintptr_t self) {
  if (self == g_emulator.load(std::memory_order_acquire)) g_emulator_deleted.store(true, std::memory_order_release);
}

using EndFrame = void (*)(std::uintptr_t, std::uintptr_t);
EndFrame g_original_end = nullptr;
void emulator_end_frame(std::uintptr_t self, std::uintptr_t frame) {
  g_original_end(self, frame);
  g_calls.end_frame(frame != 0 ? field<void*>(frame, kFrameCommands) : nullptr);
}
int emulator_type(std::uintptr_t) { return kDeviceType; }

// While false, Lua keeps the desktop's VR menus: they bunch up and a click moves the player.
bool vr_app_build(const void*) { return g_calls.active != nullptr && g_calls.active(); }

// An absolute jump to `hook` within rel32 reach of `from`, or null.
void* near_stub(const unsigned char* from, const void* hook) {
  const std::array<unsigned char, 12> jump = jump_to(hook);
  void* stub = map_near(from, jump.size());
  if (stub == nullptr) return nullptr;
  std::memcpy(stub, jump.data(), jump.size());
  return mprotect(stub, jump.size(), PROT_READ | PROT_EXEC) == 0 ? stub : nullptr;
}

// Writes a 5-byte jmp (0xe9) or call (0xe8) from `at` to `target`.
bool write_rel32(unsigned char* at, unsigned char opcode, const void* target) {
  std::array<unsigned char, kCallSize> instruction = {opcode};
  const auto offset = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(target) -
                                                reinterpret_cast<std::intptr_t>(at + instruction.size()));
  std::memcpy(&instruction[1], &offset, sizeof offset);
  return write_code(at, instruction);
}

unsigned char* allow_vr_flags(void* map, const GuestView* extra) {
  for (const std::string_view name : g_allowed_flags) {
    const GuestView view{name.data(), name.size()};
    if (unsigned char* entry = g_find_flag(map, &view)) entry[kEntryAllowed] = 1;
  }
  return g_find_flag(map, extra);
}

// The function is 8 bytes, too short for an absolute jump: a rel32 jump goes
// to one placed nearby.
void install_vr_app_build(std::uintptr_t header_address, PatchLog& log) {
  std::span<unsigned char> text = text_section(header_address);
  const unsigned char* name = unique_string(text_section(header_address, "__cstring"), "IsVRAppBuild");
  unsigned char* function = inside(text, name != nullptr ? locate_vr_app_build(text, name) : nullptr, sizeof kReturnsFalse);
  if (function == nullptr) {
    log.say(": IsVRAppBuild not found; the desktop's VR menus stay");
    return;
  }
  const void* stub = near_stub(function, reinterpret_cast<const void*>(&vr_app_build));
  if (stub == nullptr || !write_rel32(function, 0xe9, stub)) {
    log.say(": IsVRAppBuild not patched; the desktop's VR menus stay");
  }
}

bool is_emulator(std::uintptr_t emulator) {
  const auto vtable = field<std::uintptr_t>(emulator, 0);
  const auto type_info = read_at<std::uintptr_t>(reinterpret_cast<const void*>(vtable - 8));
  if (type_info == 0) return false;
  const auto name = field<std::uintptr_t>(type_info, 8) & ~(std::uintptr_t{1} << 63);
  return name != 0 && std::string_view(reinterpret_cast<const char*>(name)) == kEmulatorType;
}

bool make_vtable(std::uintptr_t vtable) {
  const std::optional<std::size_t> eye_targets =
      find_eye_target_slot({reinterpret_cast<const std::uintptr_t*>(vtable), kVtableSlots});
  if (!eye_targets || *eye_targets / 8 < kEyeTargetIndex || *eye_targets / 8 > kEyeTargetIndex + kMaxSlotShift) {
    return false;
  }
  const std::size_t shift = *eye_targets / 8 - kEyeTargetIndex;
  std::memcpy(g_vtable.data(), reinterpret_cast<const void*>(vtable - 16),
              (2 + kVtableSlots + shift) * sizeof(std::uintptr_t));
  std::uintptr_t* slots = g_vtable.data() + 2;
  slots[kUpdate / 8] = reinterpret_cast<std::uintptr_t>(&emulator_update);
  slots[kHaptic / 8] = reinterpret_cast<std::uintptr_t>(&emulator_haptic);
  slots[kRecenter / 8] = reinterpret_cast<std::uintptr_t>(&emulator_recenter);
  slots[kGetState / 8] = reinterpret_cast<std::uintptr_t>(&emulator_state);
  slots[kName / 8] = reinterpret_cast<std::uintptr_t>(&emulator_name);
  slots[kType / 8] = reinterpret_cast<std::uintptr_t>(&emulator_type);
  slots[kDeletingDestructor] = reinterpret_cast<std::uintptr_t>(&emulator_delete);
  g_original_end = reinterpret_cast<EndFrame>(slots[kEndFrameIndex + shift]);
  slots[kEndFrameIndex + shift] = reinterpret_cast<std::uintptr_t>(&emulator_end_frame);
  g_class_vtable = vtable;
  g_eye_target_slot = *eye_targets;
  return true;
}

// Gives this one object Nightcap's vtable and makes its eye targets, which
// nothing in the client does. A later emulator takes over only once the one
// in use was deleted and its device does not hold it: a graphics device made
// again. Further views on the same device keep using the one it holds.
bool activate(std::uintptr_t engine, std::uintptr_t emulator) {
  using CreateEyeTargets = void (*)(std::uintptr_t, std::uintptr_t);
  const std::lock_guard guard(g_activate_lock);
  const std::uintptr_t current = g_emulator.load(std::memory_order_acquire);
  if (current == emulator) return true;
  if (g_failed) return false;
  const auto fail = [](const char* why) {
    std::fprintf(stderr, "[vr] the client's VR device is not as expected (%s); staying on the desktop\n", why);
    g_failed = true;
    return false;
  };
  if (current != 0 && !g_emulator_deleted.load(std::memory_order_acquire)) return false;
  if (!is_emulator(emulator)) return fail("not DebugDeviceVR");
  const auto device = field<std::uintptr_t>(emulator, kEmulatorDevice);
  if (device == 0 || device != field<std::uintptr_t>(engine, kEngineDevice)) return fail("device");
  if (field<std::int32_t>(emulator, kEyeWidth) != kEmulatorEyeSize ||
      field<std::int32_t>(emulator, kEyeHeight) != kEmulatorEyeSize) {
    return fail("eye size");
  }

  const auto get_vr = read_at<std::uintptr_t>(reinterpret_cast<const void*>(field<std::uintptr_t>(device, 0) + kDeviceVrSlot));
  if (!matches(kDeviceGetVr, reinterpret_cast<const unsigned char*>(get_vr))) return fail("graphics device");
  const std::uint32_t vr_field = read_at<std::uint32_t>(reinterpret_cast<const void*>(get_vr + kGetVrDeviceField));
  const std::uint32_t on_field = read_at<std::uint32_t>(reinterpret_cast<const void*>(get_vr + kGetVrEnabledField));
  const auto held = field<std::uintptr_t>(device, vr_field);
  if (current != 0 && held == current) return false;
  if (held != 0) return fail("the graphics device has a VR device");

  const auto vtable = field<std::uintptr_t>(emulator, 0);
  if (g_class_vtable == 0 && !make_vtable(vtable)) return fail("no eye-target slot");
  if (vtable != g_class_vtable) return fail("a different VR device class");

  std::uint32_t width = 0, height = 0;
  g_calls.eye_size(&width, &height);
  std::memcpy(reinterpret_cast<void*>(emulator + kEyeWidth), &width, sizeof width);
  std::memcpy(reinterpret_cast<void*>(emulator + kEyeHeight), &height, sizeof height);
  reinterpret_cast<CreateEyeTargets>(read_at<std::uintptr_t>(reinterpret_cast<const void*>(vtable + g_eye_target_slot)))(
      emulator, device);
  for (std::size_t eye = 0; eye < 2; ++eye) {
    if (field<std::uintptr_t>(emulator, kEyeFramebuffers + eye * 16) == 0) return fail("no eye targets");
  }
  const auto ours = reinterpret_cast<std::uintptr_t>(g_vtable.data() + 2);
  std::memcpy(reinterpret_cast<void*>(emulator), &ours, sizeof ours);
  std::memcpy(reinterpret_cast<void*>(device + vr_field), &emulator, sizeof emulator);
  *reinterpret_cast<unsigned char*>(device + on_field) = 1;
  g_vr_field = vr_field;
  g_device.store(device, std::memory_order_relaxed);
  g_device_on.store(reinterpret_cast<unsigned char*>(device + on_field), std::memory_order_relaxed);
  g_emulator_deleted.store(false, std::memory_order_relaxed);
  g_emulator.store(emulator, std::memory_order_release);
  std::fprintf(stderr, "[vr] client VR device on%s, eyes %ux%u\n", current != 0 ? " for a new graphics device" : "",
               width, height);
  return true;
}

std::uintptr_t get_vr_device(std::uintptr_t engine) {
  const auto emulator = field<std::uintptr_t>(engine, kEngineEmulator);
  const bool active = emulator != 0 && g_calls.active();
  const auto device = field<std::uintptr_t>(engine, kEngineDevice);
  // The device draws to the headset only while it is on, else to the window.
  const std::uintptr_t ours = g_emulator.load(std::memory_order_acquire);
  if (emulator != 0 && ours != 0 && device == g_device.load(std::memory_order_relaxed) &&
      field<std::uintptr_t>(device, g_vr_field) == ours) {
    *g_device_on.load(std::memory_order_relaxed) = active ? 1 : 0;
  }
  if (active && activate(engine, emulator)) return emulator;
  using VrOf = std::uintptr_t (*)(std::uintptr_t);
  return reinterpret_cast<VrOf>(field<std::uintptr_t>(field<std::uintptr_t>(device, 0), kDeviceVrSlot))(device);
}

}

const unsigned char* locate_vr_app_build(std::span<unsigned char> text, const unsigned char* name) {
  const unsigned char* found = nullptr;
  bool twice = false;
  for_each_rip_lea(text, [&](std::size_t at, const unsigned char* target) {
    if (target != name || at < 7 || std::memcmp(&text[at], kLeaRcx, sizeof kLeaRcx) != 0 ||
        std::memcmp(&text[at - 7], kLeaRsi, sizeof kLeaRsi) != 0) {
      return true;
    }
    const unsigned char* function = rel32_target(&text[at - 7], 3, 7);
    if (inside(text, function, sizeof kReturnsFalse) == nullptr ||
        std::memcmp(function, kReturnsFalse, sizeof kReturnsFalse) != 0) {
      return true;
    }
    twice = found != nullptr;
    found = function;
    return !twice;
  });
  return twice ? nullptr : found;
}

std::optional<std::array<unsigned char*, 2>> locate_flag_filter_calls(std::span<unsigned char> text) {
  std::array<unsigned char*, 2> calls{};
  std::size_t count = 0;
  const std::size_t length = std::size(kExtraAllowed);
  for (std::size_t at = 0; at + length <= text.size(); ++at) {
    if (!matches(kExtraAllowed, text.data() + at)) continue;
    if (count == calls.size()) return std::nullopt;
    calls[count++] = text.data() + at + kExtraAllowedCall;
  }
  if (count != calls.size() || rel32_target(calls[0], 1, kCallSize) != rel32_target(calls[1], 1, kCallSize)) {
    return std::nullopt;
  }
  return calls;
}

bool install_flag_allowance(std::uintptr_t header_address, std::span<const std::string_view> names) {
  PatchLog log("VR flags");
  std::span<unsigned char> text = text_section(header_address);
  const auto calls = locate_flag_filter_calls(text);
  log.searched();
  const unsigned char* find = calls ? rel32_target(calls->at(0), 1, kCallSize) : nullptr;
  if (find == nullptr || inside(text, find, 1) == nullptr) {
    log.skipped("the client drops Nightcap's VR flags");
    return false;
  }
  void* stub = near_stub(calls->at(0), reinterpret_cast<const void*>(&allow_vr_flags));
  if (stub == nullptr) {
    log.skipped("the client drops Nightcap's VR flags");
    return false;
  }
  g_find_flag = reinterpret_cast<FindFlag>(find);
  g_allowed_flags.assign(names.begin(), names.end());
  for (unsigned char* call : *calls) {
    if (!write_rel32(call, 0xe8, stub)) {
      log.skipped("some of Nightcap's VR flags may be dropped");
      return false;
    }
  }
  log.say(" applied: the client accepts Nightcap's %zu VR flags", names.size());
  return true;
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
  if (log.jump(sites->get_device, reinterpret_cast<const void*>(&get_vr_device))) {
    install_vr_app_build(header_address, log);
    return true;
  }
  write_code(sites->emulator_gate, gate);
  return false;
}

std::optional<std::size_t> find_eye_target_slot(std::span<const std::uintptr_t> slots) {
  std::optional<std::size_t> found;
  for (std::size_t slot = 0; slot < slots.size(); ++slot) {
    if (slots[slot] == 0) continue;  // past the vtable's end
    const std::span code(reinterpret_cast<const unsigned char*>(slots[slot]), kEyeTargetScan);
    const auto end = std::ranges::search(code, kPopRet).begin();
    if (std::ranges::search(code.begin(), end, std::begin(kSetsValid), std::end(kSetsValid)).empty()) continue;
    if (found) return std::nullopt;
    found = slot * 8;
  }
  return found;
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
