// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "client_patches.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>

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

// Nightcap owns client updates. With no updater the client skips its version
// check and never starts RobloxPlayerInstaller to replace its own bundle.
bool no_updater() { return false; }

constexpr std::int16_t X = kAnyByte;

// Crashpad setup, through its first call. Unique in 0.746 and 0.747.
constexpr std::int16_t kCrashInit[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53, 0x48, 0x81, 0xec, 0x90, 0x01,
                                       0x00, 0x00, 0x48, 0x89, 0xfe, 0xc7, 0x45, 0xec, 0x05, 0x00, 0x00, 0x00,
                                       0x48, 0x8d, 0x9d, 0x70, 0xfe, 0xff, 0xff, 0x48, 0x89, 0xdf, 0xe8};
// Where it stores the handle: mov %r14, global(%rip); test %r14, %r14.
constexpr std::size_t kCrashHandleStore = 0x8a;
constexpr unsigned char kStoreOpcode[] = {0x4c, 0x89, 0x35};
constexpr unsigned char kStoreFollower[] = {0x4d, 0x85, 0xf6};

// MacUpdateController's updater-exists check, through its second message
// send. Unique in 0.746 and 0.747.
constexpr std::int16_t kUpdaterExists[] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x48, 0x49, 0x89,
    0xfc, 0x48, 0x8b, 0x3d, X,    X,    X,    X,    0x48, 0x8b, 0x35, X,    X,    X,    X,    0x4c, 0x8b, 0x35, X,
    X,    X,    X,    0x41, 0xff, 0xd6, 0x48, 0x89, 0xc7, 0xe8, X,    X,    X,    X,    0x48, 0x89, 0xc3, 0x49, 0x8b,
    0x94, 0x24, 0x08, 0x01, 0x00, 0x00, 0x48, 0x8b, 0x35, X,    X,    X,    X,    0x48, 0x89, 0xc7, 0x41, 0xff, 0xd6};

bool find_crash_handle(unsigned char* function) {
  unsigned char* store = function + kCrashHandleStore;
  if (std::memcmp(store, kStoreOpcode, sizeof kStoreOpcode) != 0 ||
      std::memcmp(store + 7, kStoreFollower, sizeof kStoreFollower) != 0) {
    return false;
  }
  std::int32_t displacement = 0;
  std::memcpy(&displacement, store + 3, sizeof displacement);
  g_crash_handle = reinterpret_cast<void***>(store + 7 + displacement);
  return true;
}

struct Patch {
  const char* executable;
  const char* name;
  std::span<const std::int16_t> pattern;
  const void* hook;
  bool (*prepare)(unsigned char* function);
};

// Each patch is skipped unless its pattern matches exactly once, so a client
// build with other code is never touched.
const Patch kPatches[] = {
    {"RobloxPlayer", "inert crash reporter", kCrashInit, reinterpret_cast<const void*>(&install_inert_crash_handle),
     &find_crash_handle},
    {"RobloxPlayer", "no client self-update", kUpdaterExists, reinterpret_cast<const void*>(&no_updater), nullptr},
};

// The mapped __TEXT,__text of the Mach-O image at `header_address`.
std::span<unsigned char> text_section(std::uintptr_t header_address) {
  constexpr std::uint32_t kMagic64 = 0xfeedfacf;
  constexpr std::uint32_t kSegment64 = 0x19;
  constexpr std::size_t kHeaderSize = 32, kSegmentSize = 72, kSectionSize = 80;
  const auto* header = reinterpret_cast<const unsigned char*>(header_address);
  const auto u32 = [](const unsigned char* at) {
    std::uint32_t value = 0;
    std::memcpy(&value, at, sizeof value);
    return value;
  };
  const auto u64 = [](const unsigned char* at) {
    std::uint64_t value = 0;
    std::memcpy(&value, at, sizeof value);
    return value;
  };
  if (u32(header) != kMagic64) return {};
  const std::uint32_t commands = u32(header + 16);
  const unsigned char* command = header + kHeaderSize;
  for (std::uint32_t i = 0; i < commands; ++i, command += u32(command + 4)) {
    if (u32(command) != kSegment64 || std::strncmp(reinterpret_cast<const char*>(command + 8), "__TEXT", 16) != 0) continue;
    const std::uint64_t segment_address = u64(command + 24);
    const unsigned char* section = command + kSegmentSize;
    for (std::uint32_t s = 0; s < u32(command + 64); ++s, section += kSectionSize) {
      if (std::strncmp(reinterpret_cast<const char*>(section), "__text", 16) != 0) continue;
      return {reinterpret_cast<unsigned char*>(header_address + (u64(section + 32) - segment_address)), u64(section + 40)};
    }
  }
  return {};
}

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

std::optional<std::size_t> find_unique(std::span<const unsigned char> code, std::span<const std::int16_t> pattern) {
  const auto fixed_end = std::find(pattern.begin(), pattern.end(), kAnyByte);
  const std::size_t fixed = static_cast<std::size_t>(fixed_end - pattern.begin());
  if (fixed == 0 || code.size() < pattern.size()) return std::nullopt;
  std::array<unsigned char, 64> prefix{};
  const std::size_t prefix_size = std::min(fixed, prefix.size());
  std::copy_n(pattern.begin(), prefix_size, prefix.begin());

  std::optional<std::size_t> found;
  const std::size_t last = code.size() - pattern.size();
  for (std::size_t at = 0; at <= last; ++at) {
    const void* hit = memmem(code.data() + at, last - at + prefix_size, prefix.data(), prefix_size);
    if (hit == nullptr) break;
    at = static_cast<std::size_t>(static_cast<const unsigned char*>(hit) - code.data());
    const bool matches = std::equal(pattern.begin(), pattern.end(), code.begin() + static_cast<std::ptrdiff_t>(at),
                                    [](std::int16_t want, unsigned char have) { return want == kAnyByte || want == have; });
    if (!matches) continue;
    if (found) return std::nullopt;
    found = at;
  }
  return found;
}

void apply_client_patches(std::string_view executable, std::uintptr_t header_address) {
  std::span<unsigned char> text;
  for (const Patch& patch : kPatches) {
    if (executable != patch.executable) continue;
    if (text.empty()) text = text_section(header_address);
    const auto started = std::chrono::steady_clock::now();
    const std::optional<std::size_t> match = find_unique(text, patch.pattern);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    unsigned char* target = match ? text.data() + *match : nullptr;
    if (target == nullptr || (patch.prepare != nullptr && !patch.prepare(target))) {
      std::fprintf(stderr, "[nightcap] patch '%s' skipped: client code differs (%.1f ms)\n", patch.name, ms);
      continue;
    }
    const auto code = jump_to(patch.hook);
    // The updater's test launch reads the start of these lines.
    std::fprintf(stderr, "[nightcap] patch '%s' %s\n", patch.name, write_code(target, code) ? "applied" : "failed");
    std::fprintf(stderr, "[nightcap] patch '%s' located at %p in %.1f ms\n", patch.name, static_cast<void*>(target), ms);
  }
}

}  // namespace nightcap::run
