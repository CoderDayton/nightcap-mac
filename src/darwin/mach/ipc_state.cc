// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// thread_get_state for the calling thread. The client calls it only from
// Crashpad's SimulateCrash, on mach_thread_self(); another thread's registers
// would need ptrace or a signal round trip, so that fails with KERN_FAILURE.

#include <unistd.h>

#include <cstring>

#include "generated/abi.h"
#include "ipc_port.h"
#include "registry.h"

namespace nightcap::darwin::ipc {
namespace {

using abi::darwin_x86_thread_state64;

struct StateHeader {
    std::int32_t flavor;
    std::uint32_t count;
};

Return fill(std::int32_t flavor, std::uint32_t* state, std::uint32_t* count, const darwin_x86_thread_state64& caller) {
    struct alignas(16) Fx {
        std::byte area[512];
    } fx{};
    abi::darwin_x86_float_state64 fp{};
    abi::darwin_x86_exception_state64 exception{};
    abi::x86_debug_state64 debug{};
    const void* body = nullptr;
    std::uint32_t words = 0;
    std::int32_t inner = 0;
    switch (flavor) {
    case abi::DARWIN_x86_THREAD_STATE64:
    case abi::DARWIN_x86_THREAD_STATE:
        body = &caller;
        words = abi::DARWIN_x86_THREAD_STATE64_COUNT;
        inner = abi::DARWIN_x86_THREAD_STATE64;
        break;
    case abi::DARWIN_x86_FLOAT_STATE64:
    case abi::DARWIN_x86_FLOAT_STATE:
        // Darwin's layout is the FXSAVE area behind 8 reserved bytes.
        asm volatile("fxsave64 %0" : "=m"(fx));
        static_assert(sizeof fp >= 8 + sizeof fx.area);
        std::memcpy(reinterpret_cast<std::byte*>(&fp) + 8, fx.area, sizeof fx.area);
        body = &fp;
        words = abi::DARWIN_x86_FLOAT_STATE64_COUNT;
        inner = abi::DARWIN_x86_FLOAT_STATE64;
        break;
    case abi::DARWIN_x86_EXCEPTION_STATE64:
    case abi::DARWIN_x86_EXCEPTION_STATE:
        body = &exception;
        words = abi::DARWIN_x86_EXCEPTION_STATE64_COUNT;
        inner = abi::DARWIN_x86_EXCEPTION_STATE64;
        break;
    case abi::DARWIN_x86_DEBUG_STATE64:
    case abi::DARWIN_x86_DEBUG_STATE:  // debug registers are unreadable here; reads as none set
        body = &debug;
        words = abi::DARWIN_x86_DEBUG_STATE64_COUNT;
        inner = abi::DARWIN_x86_DEBUG_STATE64;
        break;
    default: return abi::DARWIN_KERN_INVALID_ARGUMENT;
    }
    const bool wrapped = flavor != inner;
    const std::uint32_t total = words + (wrapped ? 2 : 0);
    if (*count < total) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (wrapped) {
        const StateHeader header{inner, words};
        std::memcpy(state, &header, sizeof header);
        state += 2;
    }
    std::memcpy(state, body, std::size_t{words} * 4);
    *count = total;
    return abi::DARWIN_KERN_SUCCESS;
}

}  // namespace

extern "C" [[gnu::visibility("hidden")]] Return nightcap_darwin_thread_state(Name thread, std::int32_t flavor,
                                                                             std::uint32_t* state, std::uint32_t* count,
                                                                             const darwin_x86_thread_state64* caller) {
    const std::optional<mach::Port> port = mach::find_port(thread);
    if (!port || port->kind != mach::Kind::kThread) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    if (state == nullptr || count == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (port->value != gettid()) return abi::DARWIN_KERN_FAILURE;
    return fill(flavor, state, count, *caller);
}

extern "C" Return nightcap_darwin_thread_get_state(Name, std::int32_t, std::uint32_t*, std::uint32_t*);

// Saves the caller's registers as x86_thread_state64 at entry, so rip is the
// return address and rsp the caller's after the call, then hands them on.
asm(R"(
  .text
  .p2align 4
  .globl nightcap_darwin_thread_get_state
  .hidden nightcap_darwin_thread_get_state
  .type nightcap_darwin_thread_get_state, @function
nightcap_darwin_thread_get_state:
  endbr64
  subq $184, %rsp
  movq %rax, 0(%rsp)
  movq %rbx, 8(%rsp)
  movq %rcx, 16(%rsp)
  movq %rdx, 24(%rsp)
  movq %rdi, 32(%rsp)
  movq %rsi, 40(%rsp)
  movq %rbp, 48(%rsp)
  leaq 192(%rsp), %rax
  movq %rax, 56(%rsp)
  movq %r8, 64(%rsp)
  movq %r9, 72(%rsp)
  movq %r10, 80(%rsp)
  movq %r11, 88(%rsp)
  movq %r12, 96(%rsp)
  movq %r13, 104(%rsp)
  movq %r14, 112(%rsp)
  movq %r15, 120(%rsp)
  movq 184(%rsp), %rax
  movq %rax, 128(%rsp)
  pushfq
  popq %rax
  movq %rax, 136(%rsp)
  xorl %eax, %eax
  movw %cs, %ax
  movq %rax, 144(%rsp)
  movw %fs, %ax
  movq %rax, 152(%rsp)
  movw %gs, %ax
  movq %rax, 160(%rsp)
  movq %rsp, %r8
  call nightcap_darwin_thread_state
  addq $184, %rsp
  ret
  .size nightcap_darwin_thread_get_state, .-nightcap_darwin_thread_get_state
)");

static_assert(sizeof(darwin_x86_thread_state64) == 168);

}  // namespace nightcap::darwin::ipc

namespace nightcap::darwin::ipc {

void register_thread_state(loader::HostLibrary& library) {
    define(library, "_thread_get_state", &nightcap_darwin_thread_get_state);
}

}  // namespace nightcap::darwin::ipc
