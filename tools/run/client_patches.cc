// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "client_patches.h"

#include <sys/mman.h>
#include <unistd.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>

namespace nightcap::run {
namespace {

std::intptr_t g_slide = 0;

constexpr std::uintptr_t kCrashHandleGlobal = 0x107b79658;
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
  *reinterpret_cast<void***>(kCrashHandleGlobal + static_cast<std::uintptr_t>(g_slide)) = handle;
}

// Nightcap owns client updates. With no updater the client skips its version
// check and never starts RobloxPlayerInstaller to replace its own bundle.
bool no_updater() { return false; }

struct Patch {
  const char* executable;
  const char* name;
  std::uintptr_t vaddr;
  std::span<const unsigned char> expected;
  const void* hook;
};

// The patches target one client build; each is skipped unless the bytes at its
// address match, so another build is never touched.
constexpr unsigned char kCrashInitPrologue[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53, 0x48, 0x81, 0xec, 0x90, 0x01, 0x00, 0x00};
// MacUpdateController's updater-exists check, through its first message send.
constexpr unsigned char kUpdaterExistsPrologue[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48,
                                                    0x83, 0xec, 0x48, 0x49, 0x89, 0xfc, 0x48, 0x8b, 0x3d, 0x01, 0x5f, 0x30, 0x07};

const Patch kPatches[] = {
    {"RobloxPlayer", "inert crash reporter", 0x105960b36, kCrashInitPrologue, reinterpret_cast<const void*>(&install_inert_crash_handle)},
    {"RobloxPlayer", "no client self-update", 0x10001f75c, kUpdaterExistsPrologue, reinterpret_cast<const void*>(&no_updater)},
};

std::array<unsigned char, 12> jump_to(const void* hook) {
  std::array<unsigned char, 12> code = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
  const auto address = reinterpret_cast<std::uintptr_t>(hook);
  std::memcpy(&code[2], &address, sizeof address);
  return code;
}

bool write_code(void* target, std::span<const unsigned char> bytes) {
  const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
  const auto start = reinterpret_cast<std::uintptr_t>(target) & ~(page - 1);
  const auto end = (reinterpret_cast<std::uintptr_t>(target) + bytes.size() + page - 1) & ~(page - 1);
  if (mprotect(reinterpret_cast<void*>(start), end - start, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return false;
  std::memcpy(target, bytes.data(), bytes.size());
  return mprotect(reinterpret_cast<void*>(start), end - start, PROT_READ | PROT_EXEC) == 0;
}

}  // namespace

void apply_client_patches(std::string_view executable, std::intptr_t slide) {
  g_slide = slide;
  for (const Patch& patch : kPatches) {
    if (executable != patch.executable) continue;
    auto* target = reinterpret_cast<unsigned char*>(patch.vaddr + static_cast<std::uintptr_t>(slide));
    if (std::memcmp(target, patch.expected.data(), patch.expected.size()) != 0) {
      std::fprintf(stderr, "[nightcap] patch '%s' skipped: client code differs\n", patch.name);
      continue;
    }
    const auto code = jump_to(patch.hook);
    if (!write_code(target, code)) std::fprintf(stderr, "[nightcap] patch '%s' failed\n", patch.name);
  }
}

}  // namespace nightcap::run
