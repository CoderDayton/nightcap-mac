// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pattern.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

#include "patches.h"

namespace nightcap::run {

// A mapped __TEXT section of the Mach-O image at `header_address`.
std::span<unsigned char> text_section(std::uintptr_t header_address, const char* name) {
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

bool matches(std::span<const std::int16_t> pattern, const unsigned char* code) {
  return std::equal(pattern.begin(), pattern.end(), code,
                    [](std::int16_t want, unsigned char have) { return want == kAnyByte || want == have; });
}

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
    if (!matches(pattern, code.data() + at)) continue;
    if (found) return std::nullopt;
    found = at;
  }
  return found;
}

// Each patch is skipped unless its pattern matches exactly once, so a client
// build with other code is never touched.
void apply_client_patches(std::string_view executable, std::uintptr_t header_address) {
  const Patch* const patches[] = {&inert_crash_reporter(), &no_client_self_update()};
  std::span<unsigned char> text;
  for (const Patch* patch : patches) {
    if (executable != patch->executable) continue;
    if (text.empty()) text = text_section(header_address);
    const auto started = std::chrono::steady_clock::now();
    const std::optional<std::size_t> match = find_unique(text, patch->pattern);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    unsigned char* target = match ? text.data() + *match : nullptr;
    if (target == nullptr || (patch->prepare != nullptr && !patch->prepare(target))) {
      std::fprintf(stderr, "[nightcap] patch '%s' skipped: client code differs (%.1f ms)\n", patch->name, ms);
      continue;
    }
    const auto code = jump_to(patch->hook);
    // The updater's test launch reads the start of these lines.
    std::fprintf(stderr, "[nightcap] patch '%s' %s\n", patch->name, write_code(target, code) ? "applied" : "failed");
    std::fprintf(stderr, "[nightcap] patch '%s' located at %p in %.1f ms\n", patch->name, static_cast<void*>(target), ms);
  }
}

}
