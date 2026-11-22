// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <span>

#include "patches.h"
#include "pattern.h"

extern "C" {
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
)");

namespace nightcap::run {
namespace {

std::atomic<QuicRttObserver> g_rtt_observer{nullptr};

constexpr std::int16_t kRttUpdate[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,
                                       0x53, 0x50, 0x49, 0x89, 0xd6, 0x49, 0x89, 0xf7, 0x48, 0x89, 0xfb, 0x48,
                                       0x8b, 0x87, 0x50, 0x20, 0x00, 0x00, 0x48, 0x83, 0xf8, 0xff, 0x0f, 0x84};
constexpr std::size_t kRttPrologue = 14;
constexpr std::size_t kMinRtt = 0x2050;
constexpr std::size_t kSmoothedRtt = 0x2058;
constexpr std::size_t kRttStoreSearch = 0x200;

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

}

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

}
