// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>

#include "patches/patches.h"

namespace nightcap::run {
namespace {

// Back(weak_ptr<DataModel>*): lock it, find GuiService (DataModel + 0x1f0), fire ShowLeaveConfirmation, the
// signal at GuiService + kBackSignal (0x1a0 in 0.748, 0x1a8 in 0.749).
constexpr std::int16_t kBack[] = {0x55, 0x48, 0x89, 0xe5, 0x53, 0x48, 0x83, 0xec, 0x18, 0x48, 0x89, 0xfb, 0x0f, 0x57,
                                  0xc0, 0x0f, 0x29, 0x45, 0xe0, 0x48, 0x8b, 0x7f, 0x08, 0x48, 0x85, 0xff, 0x74, X,
                                  0xe8, X,    X,    X,    X,    0x48, 0x89, 0x45, 0xe8, 0x48, 0x85, 0xc0, 0x74, X,
                                  0x48, 0x8b, 0x3b, 0x48, 0x89, 0x7d, 0xe0, 0x48, 0x85, 0xff, 0x74, X,    0x48, 0x81,
                                  0xc7, 0xf0, 0x01, 0x00, 0x00, 0xe8, X,    X,    X,    X,    0x48, 0x85, 0xc0, 0x74,
                                  X,    0x48, 0x05, X,    X,    0x00, 0x00, 0x48, 0x89, 0xc7, 0xe8};
constexpr std::size_t kBackSignal = 73;
// The signal's reflection: lea rdi, descriptor; lea rdx, name; mov esi, offset.
constexpr unsigned char kLeaRdi[] = {0x48, 0x8d, 0x3d}, kLeaRdx[] = {0x48, 0x8d, 0x15};
constexpr unsigned char kMovEsi = 0xbe;
constexpr std::size_t kLeaLength = 7;
constexpr std::string_view kSignalName = "ShowLeaveConfirmation";
// The input bridge getter: kind 3 picks the second of two statics.
constexpr std::int16_t kInputBridge[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53, 0x89, 0xfb, 0x8a, 0x05, X,
                                         X,    X,    X,    0x84, 0xc0, 0x74, X,    0x8a, 0x05, X,    X,    X,
                                         X,    0x84, 0xc0, 0x74, X,    0x83, 0xfb, 0x03, 0x48, 0x8d, 0x0d, X,
                                         X,    X,    X,    0x48, 0x8d, 0x05, X,    X,    X,    X,    0x48, 0x0f,
                                         0x44, 0xc1};
// Where the bridge hands its DataModel a task: make(task, 0x38, 8, ...); submit(DataModel, task, 1); free(task).
constexpr std::int16_t kSubmit[] = {0xbe, 0x38, 0x00, 0x00, 0x00, 0xba, 0x08, 0x00, 0x00, 0x00, 0xe8, X,    X,
                                    X,    X,    0x48, 0x8d, 0xb5, 0x70, 0xff, 0xff, 0xff, 0x4c, 0x89, 0xe7, 0xba,
                                    0x01, 0x00, 0x00, 0x00, 0xe8, X,    X,    X,    X,    0x48, 0x8d, 0xbd, 0x70,
                                    0xff, 0xff, 0xff, 0xe8};
constexpr std::size_t kMakeCall = 10, kSubmitCall = 30, kFreeCall = 42;
// Just before it: lock the bridge's weak_ptr (control block, then object).
constexpr std::int16_t kLockDataModel[] = {0x49, 0x8b, 0xbf, X,    X,    0x00, 0x00, 0x48, 0x85, 0xff, 0x0f,
                                           0x84, X,    X,    X,    X,    0xe8, X,    X,    X,    X,    0x48,
                                           0x89, 0x45, X,    0x48, 0x85, 0xc0, 0x0f, 0x84, X,    X,    X,
                                           X,    0x48, 0x89, 0xc3, 0x4d, 0x8b, 0xa7, X,    X,    0x00, 0x00};
constexpr std::size_t kControlOffset = 3, kObjectOffset = 40, kLockWithin = 0x100;
constexpr int kKeyboardBridge = 4, kWriteTask = 1;

// The client's task: storage, size, alignment and its ops table, tagged 4 when heap-held.
struct Task {
  void* storage;
  std::size_t size;
  std::size_t alignment;
  std::uintptr_t ops;
};
using TaskFunction = void (*)(void*);
using TaskConstruct = void (*)(void* to, const void* from);
using MakeTask = void (*)(Task*, std::size_t, std::size_t, const void*, const void* ops, TaskConstruct);
using SubmitTask = void (*)(void* data_model, Task*, int kind);
using FreeTask = void (*)(Task*);
using InputBridge = unsigned char* (*)(int kind);

BackButtonSites g_sites;
bool g_installed = false;

// The task holds where the bridge's weak_ptr is, so Back locks it on the engine's thread.
void run_back(void* storage) { reinterpret_cast<TaskFunction>(g_sites.back)(*static_cast<void**>(storage)); }
void copy_back(void* to, const void* from) { std::memcpy(to, from, sizeof(void*)); }
void drop_back(void*) {}
// invoke, copy, move (only for inline storage), destroy.
alignas(8) const void* const kBackOps[] = {reinterpret_cast<const void*>(&run_back),
                                           reinterpret_cast<const void*>(&copy_back), nullptr,
                                           reinterpret_cast<const void*>(&drop_back)};

// libc++'s __shared_weak_count: owners - 1 at +8, -1 once the object is gone.
bool lock_owner(void* control) {
  std::atomic_ref<long> owners(*reinterpret_cast<long*>(static_cast<unsigned char*>(control) + 8));
  long seen = owners.load();
  while (seen != -1) {
    if (owners.compare_exchange_weak(seen, seen + 1)) return true;
  }
  return false;
}

void unlock_owner(void* control) {
  std::atomic_ref<long> owners(*reinterpret_cast<long*>(static_cast<unsigned char*>(control) + 8));
  if (owners.fetch_sub(1) != 0) return;
  // The last owner: destroy the object, leaving the control block, as the app is closing.
  using OnZeroShared = void (*)(void*);
  reinterpret_cast<OnZeroShared const*>(*static_cast<void**>(control))[2](control);
}

const unsigned char* call_target(const unsigned char* call) { return rel32_target(call, 1, kRel32Length); }

// Where GuiService keeps ShowLeaveConfirmation, from the one place the name is registered.
std::optional<std::uint32_t> registered_signal(std::span<unsigned char> text, std::span<unsigned char> strings) {
  const unsigned char* name = unique_string(strings, kSignalName);
  if (name == nullptr) return std::nullopt;
  std::optional<std::uint32_t> offset;
  bool twice = false;
  for_each_rip_lea(text, [&](std::size_t at, const unsigned char* target) {
    if (target != name || at < kLeaLength || at + kLeaLength + 5 > text.size()) return true;
    const unsigned char* lea = &text[at];
    if (std::memcmp(lea, kLeaRdx, sizeof kLeaRdx) != 0 || std::memcmp(lea - kLeaLength, kLeaRdi, sizeof kLeaRdi) != 0 ||
        lea[kLeaLength] != kMovEsi) {
      return true;
    }
    twice = offset.has_value();
    offset = read_at<std::uint32_t>(lea + kLeaLength + 1);
    return !twice;
  });
  return twice ? std::nullopt : offset;
}

}

std::optional<BackButtonSites> locate_back_button(std::span<unsigned char> text, std::span<unsigned char> strings) {
  const std::optional<std::size_t> back = find_unique(text, kBack);
  const std::optional<std::uint32_t> signal = registered_signal(text, strings);
  if (!back || !signal || read_at<std::uint32_t>(&text[*back + kBackSignal]) != *signal) return std::nullopt;
  const std::optional<std::size_t> bridge = find_unique(text, kInputBridge);
  const std::optional<std::size_t> submit = find_unique(text, kSubmit);
  if (!back || !bridge || !submit || *submit < kLockWithin) return std::nullopt;
  const std::optional<std::size_t> lock =
      find_unique(text.subspan(*submit - kLockWithin, kLockWithin), kLockDataModel);
  if (!lock) return std::nullopt;
  const unsigned char* lock_at = text.data() + *submit - kLockWithin + *lock;
  const auto control = read_at<std::uint32_t>(lock_at + kControlOffset);
  const auto object = read_at<std::uint32_t>(lock_at + kObjectOffset);
  if (control != object + 8) return std::nullopt;

  const unsigned char* site = text.data() + *submit;
  BackButtonSites sites{text.data() + *back,
                        text.data() + *bridge,
                        call_target(site + kMakeCall),
                        call_target(site + kSubmitCall),
                        call_target(site + kFreeCall),
                        object};
  for (const unsigned char* function : {sites.make_task, sites.submit_task, sites.free_task}) {
    if (inside(text, function, 1) == nullptr) return std::nullopt;
  }
  return sites;
}

bool install_back_button(std::uintptr_t header_address) {
  PatchLog log("back button");
  const std::optional<BackButtonSites> sites =
      locate_back_button(text_section(header_address), text_section(header_address, "__cstring"));
  log.searched();
  if (!sites) {
    log.skipped(": Escape doesn't close Roblox's menus");
    return false;
  }
  g_sites = *sites;
  g_installed = true;
  log.say(" ready: Escape goes back in Roblox's menus (%.1f ms)", log.searched());
  return true;
}

void press_back_button() {
  if (!g_installed) return;
  unsigned char* bridge = reinterpret_cast<InputBridge>(g_sites.input_bridge)(kKeyboardBridge);
  auto* weak = reinterpret_cast<void**>(bridge + g_sites.data_model);
  void* data_model = weak[0];
  void* control = weak[1];
  if (data_model == nullptr || control == nullptr || !lock_owner(control)) return;
  Task task{};
  void* capture = weak;
  reinterpret_cast<MakeTask>(g_sites.make_task)(&task, sizeof capture, alignof(void*), &capture, kBackOps,
                                                &copy_back);
  reinterpret_cast<SubmitTask>(g_sites.submit_task)(data_model, &task, kWriteTask);
  reinterpret_cast<FreeTask>(g_sites.free_task)(&task);
  unlock_owner(control);
}

}
