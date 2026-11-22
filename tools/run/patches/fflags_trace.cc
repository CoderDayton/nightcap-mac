// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string_view>

#include "patches.h"
#include "pattern.h"

extern "C" {
__attribute__((visibility("hidden"))) void* nightcap_local_flags_resume = nullptr;
void nightcap_local_flags_original(std::uintptr_t* result, const char* group, void* context, unsigned mode);
}

asm(R"(
  .text
  .p2align 4
  .globl nightcap_local_flags_original
  .hidden nightcap_local_flags_original
  .type nightcap_local_flags_original, @function
nightcap_local_flags_original:
  pushq %rbp
  movq %rsp, %rbp
  pushq %r15
  pushq %r14
  pushq %r13
  pushq %r12
  jmpq *nightcap_local_flags_resume(%rip)
  .size nightcap_local_flags_original, . - nightcap_local_flags_original
)");

namespace nightcap::run {
namespace {

constexpr std::int16_t X = kAnyByte;

constexpr std::int16_t kLocalFlagsLoad[] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x81, 0xec,
    0x48, 0x04, 0x00, 0x00, 0x41, 0x89, 0xcf, 0x49, 0x89, 0xd4, 0x49, 0x89, 0xf6, 0x48, 0x89, 0xfb,
    0x48, 0x8b, 0x05, X, X, X, X, 0x48, 0x8b, 0x00, 0x48, 0x89, 0x45, 0xd0};
constexpr std::size_t kLocalFlagsPrologue = 12;
constexpr std::size_t kGuestStringBytes = 24;

std::size_t report_local_flags(const std::uintptr_t* names, const char* status) {
  if (names[1] < names[0] || names[1] > names[2] || (names[1] - names[0]) % kGuestStringBytes != 0) return 0;
  for (std::uintptr_t at = names[0]; at < names[1]; at += kGuestStringBytes) {
    const std::string_view name = guest_string(at);
    if (!name.empty()) {
      std::fprintf(stderr, "[nightcap] FFlags: %s %.*s\n", status, static_cast<int>(name.size()), name.data());
    }
  }
  return (names[1] - names[0]) / kGuestStringBytes;
}

std::uintptr_t* trace_local_flags(std::uintptr_t* result, const char* group, void* context, unsigned mode) {
  nightcap_local_flags_original(result, group, context, mode);
  const std::size_t rejected = report_local_flags(result, "rejected");
  const std::size_t accepted = report_local_flags(result + 3, "accepted by local policy");
  if (accepted + rejected == 0) {
    std::fprintf(stderr, "[nightcap] FFlags: client returned no local policy decisions for this read\n");
  } else {
    std::fprintf(stderr, "[nightcap] FFlags: local policy accepted %zu, rejected %zu\n", accepted, rejected);
  }
  return result;
}

}

void install_fflags_trace(std::uintptr_t header_address) {
  const std::span<unsigned char> text = text_section(header_address);
  const std::optional<std::size_t> match = find_unique(text, kLocalFlagsLoad);
  if (!match) {
    std::fprintf(stderr, "[nightcap] FFlags: client policy trace unavailable for this build\n");
    return;
  }
  unsigned char* target = text.data() + *match;
  nightcap_local_flags_resume = target + kLocalFlagsPrologue;
  const auto code = jump_to(reinterpret_cast<const void*>(&trace_local_flags));
  if (!write_code(target, code)) {
    std::fprintf(stderr, "[nightcap] FFlags: could not install client policy trace\n");
  }
}

}
