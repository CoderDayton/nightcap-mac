// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "client_patches.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <vector>

extern "C" {
__attribute__((visibility("hidden"))) void* nightcap_legacy_resume = nullptr;
void nightcap_legacy_original(std::uintptr_t table, const char* name, std::size_t size, const char* id,
                              std::size_t id_size);
__attribute__((visibility("hidden"))) void* nightcap_rtt_resume = nullptr;
__attribute__((visibility("hidden"))) void nightcap_rtt_update(const unsigned char* connection);
void nightcap_rtt_stub();
}

asm(R"(
  .text
  .p2align 4
  .globl nightcap_rtt_stub
  .hidden nightcap_rtt_stub
  .type nightcap_rtt_stub, @function
nightcap_rtt_stub:
  pushq %rdi
  pushq %rsi
  pushq %rdx
  pushq %rcx
  subq $8, %rsp
  call nightcap_rtt_update
  addq $8, %rsp
  popq %rcx
  popq %rdx
  popq %rsi
  popq %rdi
  pushq %rbp
  movq %rsp, %rbp
  pushq %r15
  pushq %r14
  pushq %r13
  pushq %r12
  pushq %rbx
  pushq %rax
  jmpq *nightcap_rtt_resume(%rip)
  .size nightcap_rtt_stub, . - nightcap_rtt_stub

  .p2align 4
  .globl nightcap_legacy_original
  .hidden nightcap_legacy_original
  .type nightcap_legacy_original, @function
nightcap_legacy_original:
  pushq %rbp
  movq %rsp, %rbp
  pushq %r15
  pushq %r14
  pushq %r12
  pushq %rbx
  subq $0x60, %rsp
  jmpq *nightcap_legacy_resume(%rip)
  .size nightcap_legacy_original, . - nightcap_legacy_original
)");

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

// A mapped __TEXT section of the Mach-O image at `header_address`.
std::span<unsigned char> text_section(std::uintptr_t header_address, const char* name = "__text") {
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
      if (std::strncmp(reinterpret_cast<const char*>(section), name, 16) != 0) continue;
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

constexpr std::array<std::string_view, 6> kSkyFaces = {"bk", "dn", "ft", "lf", "rt", "up"};
constexpr std::string_view kSkyName = "Sky.Skybox";

// The face loads' wrapper: it hands its arguments on, with the texture slot
// manager + 0x260 + 16 * index, and returns `out`. Unchanged in 0.746 and 0.747.
constexpr std::int16_t kSkyLoad[] = {0x55, 0x48, 0x89, 0xe5, 0x53, 0x50, 0x48, 0x89, 0xfb, 0x89, 0xc8, 0x48, 0xc1,
                                     0xe0, 0x04, 0x48, 0x8d, 0x0c, 0x06, 0x48, 0x81, 0xc1, X,    X,    X,    X,
                                     0x0f, 0xb6, 0x45, 0x18, 0x50, 0xff, 0x75, 0x10, 0xe8, X,    X,    X,    X,
                                     0x48, 0x83, 0xc4, 0x10, 0x48, 0x89, 0xd8, 0x48, 0x83, 0xc4, 0x08, 0x5b, 0x5d, 0xc3};
constexpr std::size_t kSkySlotsAt = 22, kSkyCallAt = 34;
// Twelve in 0.747: six faces in each of the two sky renderers.
constexpr std::size_t kMinSkyCallers = 6;
constexpr std::size_t kMaxSkyCallDistance = 0x80;

using SkyInner = std::uintptr_t (*)(std::uintptr_t out, std::uintptr_t manager, std::uintptr_t content,
                                    std::uintptr_t slot, std::uintptr_t r8, std::uintptr_t r9, float f,
                                    std::uintptr_t debug_name, std::uintptr_t flag);
SkyInner g_sky_inner = nullptr;
std::uint32_t g_sky_slots = 0;

// Roblox's Content: a type, worked out from the ID while it is 0, then a
// libc++ std::string in its long form.
struct GuestContent {
  std::uint64_t type = 0;
  std::uint64_t capacity = 0;
  std::uint64_t size = 0;
  const char* data = nullptr;
};
std::array<std::string, kSkyFaces.size()>& g_sky_ids = *new std::array<std::string, kSkyFaces.size()>;
std::array<GuestContent, kSkyFaces.size()> g_sky_content;
// Hash of the content last logged for each face: one line per sky, not per load.
std::array<std::atomic<std::size_t>, kSkyFaces.size()> g_sky_logged;

std::string_view guest_string(std::uintptr_t string) {
  if (string == 0) return {};
  const auto* bytes = reinterpret_cast<const unsigned char*>(string);
  if ((bytes[0] & 1) == 0) return {reinterpret_cast<const char*>(bytes + 1), static_cast<std::size_t>(bytes[0] >> 1)};
  std::size_t size = 0;
  const char* data = nullptr;
  std::memcpy(&size, bytes + 8, sizeof size);
  std::memcpy(&data, bytes + 16, sizeof data);
  return {data, size};
}

std::size_t sky_face(std::string_view name) {
  if (name.size() != kSkyName.size() + 2 || !name.starts_with(kSkyName)) return kSkyFaces.size();
  for (std::size_t face = 0; face < kSkyFaces.size(); ++face) {
    if (name[kSkyName.size()] == kSkyFaces[face][0] - 'a' + 'A' && name[kSkyName.size() + 1] == kSkyFaces[face][1]) {
      return face;
    }
  }
  return kSkyFaces.size();
}

std::uintptr_t sky_load(std::uintptr_t out, std::uintptr_t manager, std::uintptr_t content, std::uintptr_t index,
                        std::uintptr_t r8, std::uintptr_t r9, float f, std::uintptr_t debug_name, std::uintptr_t flag) {
  const std::size_t face = sky_face(guest_string(debug_name));
  if (face < kSkyFaces.size()) {
    const std::string_view replaced = content != 0 ? guest_string(content + 8) : std::string_view();
    const std::size_t hash = std::hash<std::string_view>{}(replaced) | 1;
    if (g_sky_logged[face].exchange(hash) != hash) {
      std::fprintf(stderr, "[nightcap] custom sky face %s drawn in place of %.*s\n", kSkyFaces[face].data(),
                   static_cast<int>(replaced.size()), replaced.data());
    }
    content = reinterpret_cast<std::uintptr_t>(&g_sky_content[face]);
  }
  // The wrapper reads the index as 32 bits and the flag as a byte.
  const std::uintptr_t slot = manager + g_sky_slots + 16 * (index & 0xffffffffu);
  g_sky_inner(out, manager, content, slot, r8, r9, f, debug_name, flag & 0xffu);
  return out;
}

std::atomic<QuicRttObserver> g_rtt_observer{nullptr};

constexpr std::int16_t kRttUpdate[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,
                                       0x53, 0x50, 0x49, 0x89, 0xd6, 0x49, 0x89, 0xf7, 0x48, 0x89, 0xfb, 0x48,
                                       0x8b, 0x87, 0x50, 0x20, 0x00, 0x00, 0x48, 0x83, 0xf8, 0xff, 0x0f, 0x84};
constexpr std::size_t kRttPrologue = 14;
constexpr std::size_t kMinRtt = 0x2050;
constexpr std::size_t kSmoothedRtt = 0x2058;
constexpr std::size_t kRttStoreSearch = 0x200;

constexpr std::int16_t kFeatureRegistration[] = {0x48, 0x8d, 0x35, X, X, X, X, 0x48, 0x8d, 0x0d, X, X, X, X, 0xba};
constexpr std::int16_t kFlagGetter[] = {0x55, 0x48, 0x89, 0xe5, 0x8a, 0x05, X, X, X, X, 0x5d, 0xc3};
constexpr std::string_view kCustomTitleBar = "CustomTitleBarM1Enabled";

constexpr std::string_view kLegacyTableName = "LegacyContentTableMx";
constexpr std::string_view kAssetScheme = "rbxasset://";
constexpr std::string_view kAssetIdScheme = "rbxassetid://";
constexpr unsigned char kLegacyInsertPrologue[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56,
                                                   0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x60, 0x4d,
                                                   0x89, 0xc6, 0x49, 0x89, 0xcf, 0x48, 0x89, 0xfb};
constexpr std::size_t kLegacyReplayed = 15;
constexpr std::int16_t kLegacyInsertCall[] = {0x48, 0x8d, 0x35, X, X, X, X, 0x48, 0x8d, 0x0d, X, X, X, X, 0xba, X, X,
                                              X,    X,    0x41, 0xb8, X, X, X, X, 0x48, 0x89, 0xdf, 0xe8, X, X, X, X};
constexpr std::size_t kLegacyCallAt = 28;
constexpr std::size_t kLegacyScan = 0x10000;
constexpr std::size_t kMinLegacyEntries = 100;
constexpr std::size_t kLongestLegacyName = 512;

std::vector<const char*>& g_legacy_skipped_names = *new std::vector<const char*>;
std::atomic<std::size_t> g_legacy_skips{0};

void legacy_insert(std::uintptr_t table, const char* name, std::size_t size, const char* id, std::size_t id_size) {
  if (name != nullptr && std::binary_search(g_legacy_skipped_names.begin(), g_legacy_skipped_names.end(), name)) {
    const std::size_t skips = g_legacy_skips.fetch_add(1, std::memory_order_relaxed) + 1;
    std::fprintf(stderr, "[nightcap] legacy texture %.*s comes from the asset overlay (%zu of %zu)\n",
                 static_cast<int>(size), name, skips, g_legacy_skipped_names.size());
    return;
  }
  nightcap_legacy_original(table, name, size, id, id_size);
}

const unsigned char* unique_string(std::span<unsigned char> strings, std::string_view text) {
  const unsigned char* found = nullptr;
  const unsigned char* const end = strings.data() + strings.size();
  for (const unsigned char* at = strings.data(); at + text.size() < end;) {
    const auto* hit = static_cast<const unsigned char*>(memmem(at, static_cast<std::size_t>(end - at), text.data(), text.size()));
    if (hit == nullptr || hit + text.size() >= end) break;
    at = hit + 1;
    if (hit[text.size()] != 0 || (hit != strings.data() && hit[-1] != 0)) continue;
    if (found != nullptr) return nullptr;
    found = hit;
  }
  return found;
}

bool feature_off() { return false; }

bool matches(std::span<const std::int16_t> pattern, const unsigned char* code) {
  return std::equal(pattern.begin(), pattern.end(), code,
                    [](std::int16_t want, unsigned char have) { return want == kAnyByte || want == have; });
}

bool stores_smoothed_rtt(const unsigned char* function) {
  for (std::size_t at = 0; at + 7 <= kRttStoreSearch; ++at) {
    const unsigned char* code = function + at;
    if ((code[0] == 0x48 || code[0] == 0x4c) && code[1] == 0x89 && (code[2] & 0xc7) == 0x83 && code[3] == 0x58 &&
        code[4] == 0x20 && code[5] == 0x00 && code[6] == 0x00) {
      return true;
    }
  }
  return false;
}

}  // namespace

void set_quic_rtt_observer(QuicRttObserver observer) { g_rtt_observer.store(observer, std::memory_order_release); }

extern "C" void nightcap_rtt_update(const unsigned char* connection) {
  const QuicRttObserver observer = g_rtt_observer.load(std::memory_order_acquire);
  if (observer == nullptr) return;
  std::uint64_t min_rtt = 0;
  std::uint64_t smoothed = 0;
  std::memcpy(&min_rtt, connection + kMinRtt, sizeof min_rtt);
  std::memcpy(&smoothed, connection + kSmoothedRtt, sizeof smoothed);
  if (min_rtt == std::numeric_limits<std::uint64_t>::max()) return;
  observer(reinterpret_cast<std::uintptr_t>(connection), smoothed);
}

unsigned char* locate_sky_load(std::span<unsigned char> text, std::span<unsigned char> strings) {
  std::vector<const unsigned char*> names;
  for (const std::string_view face : kSkyFaces) {
    std::string name = std::string(kSkyName) + static_cast<char>(face[0] - 'a' + 'A') + face[1];
    const auto* hit = static_cast<const unsigned char*>(memmem(strings.data(), strings.size(), name.c_str(), name.size() + 1));
    if (hit == nullptr) return nullptr;
    names.push_back(hit);
  }
  unsigned char* load = nullptr;
  std::size_t callers = 0;
  for (std::size_t at = 1; at + 7 <= text.size(); ++at) {
    const auto* hit = static_cast<unsigned char*>(std::memchr(text.data() + at, 0x8d, text.size() - at - 6));
    if (hit == nullptr) break;
    at = static_cast<std::size_t>(hit - text.data());
    // lea r64, [rip + disp32]
    if ((hit[-1] & 0xfb) != 0x48 || (hit[1] & 0xc7) != 0x05) continue;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, hit + 2, sizeof displacement);
    if (std::find(names.begin(), names.end(), hit + 6 + displacement) == names.end()) continue;
    const std::size_t end = std::min(text.size() - 5, at + kMaxSkyCallDistance);
    for (std::size_t call = at + 6; call < end; ++call) {
      if (text[call] != 0xe8) continue;
      std::memcpy(&displacement, &text[call + 1], sizeof displacement);
      const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(call) + 5 + displacement;
      if (target < 0 || static_cast<std::size_t>(target) + std::size(kSkyLoad) > text.size()) continue;
      unsigned char* callee = text.data() + target;
      if (!std::equal(std::begin(kSkyLoad), std::end(kSkyLoad), callee,
                      [](std::int16_t want, unsigned char have) { return want == kAnyByte || want == have; })) {
        continue;
      }
      if (load != nullptr && load != callee) return nullptr;
      load = callee;
      ++callers;
      break;
    }
  }
  return callers >= kMinSkyCallers ? load : nullptr;
}

unsigned char* locate_engine_feature(std::span<unsigned char> text, std::span<unsigned char> strings,
                                     std::string_view name) {
  const auto* strings_end = strings.data() + strings.size();
  const std::size_t size = std::size(kFeatureRegistration) + 4;
  unsigned char* getter = nullptr;
  constexpr unsigned char kLeaName[] = {0x48, 0x8d, 0x35};
  for (std::size_t at = 0; at + size <= text.size(); ++at) {
    auto* site = static_cast<unsigned char*>(memmem(text.data() + at, text.size() - at, kLeaName, sizeof kLeaName));
    if (site == nullptr) break;
    at = static_cast<std::size_t>(site - text.data());
    if (at + size > text.size()) break;
    if (!matches(kFeatureRegistration, site)) continue;
    std::uint32_t length = 0;
    std::memcpy(&length, site + std::size(kFeatureRegistration), sizeof length);
    if (length != name.size()) continue;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, site + 3, sizeof displacement);
    const unsigned char* text_name = site + 7 + displacement;
    if (text_name < strings.data() || text_name + name.size() >= strings_end ||
        std::memcmp(text_name, name.data(), name.size()) != 0 || text_name[name.size()] != 0) {
      continue;
    }
    std::memcpy(&displacement, site + 10, sizeof displacement);
    const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(at) + 14 + displacement;
    if (target < 0 || static_cast<std::size_t>(target) + std::size(kFlagGetter) > text.size() ||
        !matches(kFlagGetter, text.data() + target) || getter != nullptr) {
      return nullptr;
    }
    getter = text.data() + target;
  }
  return getter;
}

std::optional<LegacyContentTable> locate_legacy_content_table(std::span<unsigned char> text,
                                                              std::span<unsigned char> strings) {
  const unsigned char* table_name = unique_string(strings, kLegacyTableName);
  if (table_name == nullptr) return std::nullopt;
  std::optional<std::size_t> anchor;
  constexpr unsigned char kLeaName[] = {0x48, 0x8d, 0x35};
  for (std::size_t at = 0; at + 7 <= text.size(); ++at) {
    const auto* site = static_cast<unsigned char*>(memmem(text.data() + at, text.size() - at, kLeaName, sizeof kLeaName));
    if (site == nullptr) break;
    at = static_cast<std::size_t>(site - text.data());
    if (at + 7 > text.size()) break;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, site + 3, sizeof displacement);
    if (site + 7 + displacement != table_name) continue;
    if (anchor) return std::nullopt;
    anchor = at;
  }
  if (!anchor) return std::nullopt;

  const unsigned char* const strings_end = strings.data() + strings.size();
  LegacyContentTable table;
  const std::size_t end = std::min(text.size(), *anchor + kLegacyScan);
  for (std::size_t at = *anchor; at + std::size(kLegacyInsertCall) <= end; ++at) {
    unsigned char* site = text.data() + at;
    if (site[0] != 0x48 || !matches(kLegacyInsertCall, site)) continue;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, site + kLegacyCallAt + 1, sizeof displacement);
    const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(at + kLegacyCallAt + 5) + displacement;
    if (target < 0 || static_cast<std::size_t>(target) + sizeof kLegacyInsertPrologue > text.size()) continue;
    unsigned char* insert = text.data() + target;
    if (table.insert == nullptr) {
      if (std::memcmp(insert, kLegacyInsertPrologue, sizeof kLegacyInsertPrologue) != 0) return std::nullopt;
      table.insert = insert;
    } else if (insert != table.insert) {
      continue;
    }
    std::memcpy(&displacement, site + 3, sizeof displacement);
    const unsigned char* name = site + 7 + displacement;
    std::uint32_t size = 0;
    std::memcpy(&size, site + 15, sizeof size);
    if (name < strings.data() || size == 0 || size > kLongestLegacyName || name + size >= strings_end || name[size] != 0) {
      return std::nullopt;
    }
    const std::string_view text_name(reinterpret_cast<const char*>(name), size);
    if (text_name.find('\0') != std::string_view::npos ||
        (!text_name.starts_with(kAssetScheme) && !text_name.starts_with(kAssetIdScheme))) {
      return std::nullopt;
    }
    table.names.push_back(text_name);
    at += std::size(kLegacyInsertCall) - 1;
  }
  if (table.names.size() < kMinLegacyEntries) return std::nullopt;
  return table;
}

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

void install_sky_hook(std::uintptr_t header_address) {
  const auto started = std::chrono::steady_clock::now();
  unsigned char* load = locate_sky_load(text_section(header_address), text_section(header_address, "__cstring"));
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  if (load == nullptr) {
    std::fprintf(stderr, "[nightcap] patch 'custom sky' skipped: client code differs (%.1f ms)\n", ms);
    return;
  }
  std::int32_t displacement = 0;
  std::memcpy(&g_sky_slots, load + kSkySlotsAt, sizeof g_sky_slots);
  std::memcpy(&displacement, load + kSkyCallAt + 1, sizeof displacement);
  g_sky_inner = reinterpret_cast<SkyInner>(load + kSkyCallAt + 5 + displacement);
  for (std::size_t face = 0; face < kSkyFaces.size(); ++face) {
    g_sky_ids[face] = "rbxasset://textures/sky/sky512_" + std::string(kSkyFaces[face]) + ".tex";
    GuestContent& content = g_sky_content[face];
    // The low bit marks the long form; Roblox never frees or grows this one.
    content.capacity = (g_sky_ids[face].size() + 1) | 1;
    content.size = g_sky_ids[face].size();
    content.data = g_sky_ids[face].c_str();
  }
  const auto code = jump_to(reinterpret_cast<const void*>(&sky_load));
  std::fprintf(stderr, "[nightcap] patch 'custom sky' %s\n", write_code(load, code) ? "applied" : "failed");
  std::fprintf(stderr, "[nightcap] patch 'custom sky' located at %p in %.1f ms\n", static_cast<void*>(load), ms);
}

void install_legacy_content_hook(std::uintptr_t header_address,
                                 const std::function<bool(std::string_view content_path)>& overlaid) {
  constexpr const char* kName = "overlaid legacy textures";
  const auto started = std::chrono::steady_clock::now();
  const std::optional<LegacyContentTable> table =
      locate_legacy_content_table(text_section(header_address), text_section(header_address, "__cstring"));
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  if (!table) {
    std::fprintf(stderr,
                 "[nightcap] patch '%s' skipped: client code differs (%.1f ms); overlay files for classic textures "
                 "will not show\n",
                 kName, ms);
    return;
  }
  std::vector<const char*> skipped;
  for (const std::string_view name : table->names) {
    if (!name.starts_with(kAssetScheme)) continue;
    const std::string_view path = name.substr(kAssetScheme.size());
    if (path.empty() || path.front() == '/' || path.find("..") != std::string_view::npos ||
        path.find('\\') != std::string_view::npos) {
      std::fprintf(stderr, "[nightcap] patch '%s': ignored the unexpected name %.*s\n", kName,
                   static_cast<int>(name.size()), name.data());
      continue;
    }
    if (overlaid(path)) skipped.push_back(name.data());
  }
  const double checked_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() - ms;
  if (skipped.empty()) {
    std::fprintf(stderr, "[nightcap] patch '%s' not needed: the overlay replaces none of %zu (%.1f ms, %.1f ms checking files)\n",
                 kName, table->names.size(), ms, checked_ms);
    return;
  }
  std::sort(skipped.begin(), skipped.end());
  skipped.erase(std::unique(skipped.begin(), skipped.end()), skipped.end());
  g_legacy_skipped_names = std::move(skipped);
  nightcap_legacy_resume = table->insert + kLegacyReplayed;
  const auto code = jump_to(reinterpret_cast<const void*>(&legacy_insert));
  const bool written = write_code(table->insert, code);
  std::fprintf(stderr, "[nightcap] patch '%s' %s: %zu of %zu names come from the overlay (%.1f ms checking files)\n",
               kName, written ? "applied" : "failed", g_legacy_skipped_names.size(), table->names.size(), checked_ms);
  std::fprintf(stderr, "[nightcap] patch '%s' located at %p in %.1f ms\n", kName, static_cast<void*>(table->insert),
               ms);
}

void install_title_bar_patch(std::uintptr_t header_address) {
  const auto started = std::chrono::steady_clock::now();
  unsigned char* getter = locate_engine_feature(text_section(header_address), text_section(header_address, "__cstring"),
                                                kCustomTitleBar);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  if (getter == nullptr) {
    std::fprintf(stderr, "[nightcap] patch 'desktop title bar' skipped: client code differs (%.1f ms)\n", ms);
    return;
  }
  const auto code = jump_to(reinterpret_cast<const void*>(&feature_off));
  std::fprintf(stderr, "[nightcap] patch 'desktop title bar' %s\n", write_code(getter, code) ? "applied" : "failed");
  std::fprintf(stderr, "[nightcap] patch 'desktop title bar' located at %p in %.1f ms\n", static_cast<void*>(getter), ms);
}

void install_rtt_hook(std::uintptr_t header_address) {
  const auto started = std::chrono::steady_clock::now();
  const std::span<unsigned char> text = text_section(header_address);
  const std::optional<std::size_t> match = find_unique(text, kRttUpdate);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  unsigned char* target = match ? text.data() + *match : nullptr;
  if (target == nullptr || !stores_smoothed_rtt(target)) {
    std::fprintf(stderr, "[nightcap] patch 'quic ping' skipped: client code differs (%.1f ms)\n", ms);
    return;
  }
  nightcap_rtt_resume = target + kRttPrologue;
  const auto code = jump_to(reinterpret_cast<const void*>(&nightcap_rtt_stub));
  std::fprintf(stderr, "[nightcap] patch 'quic ping' %s\n", write_code(target, code) ? "applied" : "failed");
  std::fprintf(stderr, "[nightcap] patch 'quic ping' located at %p in %.1f ms\n", static_cast<void*>(target), ms);
}

}  // namespace nightcap::run
