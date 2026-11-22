// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "patches.h"
#include "pattern.h"

namespace nightcap::run {
namespace {

void*** g_crash_handle = nullptr;

constexpr std::size_t kInertSlots = 128;

std::uintptr_t inert_call() { return 0; }

// Crashpad needs Mach IPC between processes and its failure aborts startup.
// Callers expect a handle whose inner object has a vtable, so this one's
// methods all do nothing.
void install_inert_crash_handle() {
  auto** vtable = static_cast<void**>(std::calloc(kInertSlots, sizeof(void*)));
  for (std::size_t i = 0; i < kInertSlots; ++i) vtable[i] = reinterpret_cast<void*>(&inert_call);
  auto** inner = static_cast<void**>(std::calloc(2, sizeof(void*)));
  inner[0] = vtable;
  auto** handle = static_cast<void**>(std::calloc(2, sizeof(void*)));
  handle[1] = inner;
  *g_crash_handle = handle;
}

constexpr std::int16_t X = kAnyByte;

constexpr std::int16_t kCrashInit[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53, 0x48, 0x81, 0xec, X,    X,
                                       0x00, 0x00, 0x48, 0x89, 0xfe, 0xc7, 0x45, 0xec, 0x05, 0x00, 0x00, 0x00,
                                       0x48, 0x8d, 0x9d, X,    X,    0xff, 0xff, 0x48, 0x89, 0xdf, 0xe8};
constexpr std::size_t kCrashHandleStoreReach = 0x100;
constexpr unsigned char kStoreOpcode[] = {0x4c, 0x89, 0x35};
constexpr unsigned char kStoreFollower[] = {0x4d, 0x85, 0xf6};

bool find_crash_handle(unsigned char* function) {
  for (unsigned char* store = function + std::size(kCrashInit); store < function + kCrashHandleStoreReach; ++store) {
    if (std::memcmp(store, kStoreOpcode, sizeof kStoreOpcode) != 0 ||
        std::memcmp(store + 7, kStoreFollower, sizeof kStoreFollower) != 0) {
      continue;
    }
    std::int32_t displacement = 0;
    std::memcpy(&displacement, store + 3, sizeof displacement);
    g_crash_handle = reinterpret_cast<void***>(store + 7 + displacement);
    return true;
  }
  return false;
}

}

const Patch& inert_crash_reporter() {
  static const Patch patch{"RobloxPlayer", "inert crash reporter", kCrashInit,
                           reinterpret_cast<const void*>(&install_inert_crash_handle), &find_crash_handle};
  return patch;
}

}
