// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Thread state flavors read from and written to a machine context, and
// thread_get_state: for the calling thread, as Crashpad's SimulateCrash asks,
// and for another process's threads this one stopped with task_suspend, as
// Crashpad's handler asks. Other threads of this process fail with KERN_FAILURE.

#include <unistd.h>

#include <cstddef>
#include <cstring>
#include <optional>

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

// Where a flavor lives in a machine context; the x86_*_STATE flavors wrap their 64-bit one in a header.
struct Layout {
    std::int32_t inner = 0;
    std::uint32_t words = 0;
    std::size_t offset = 0;  // in darwin_mcontext64; debug state has no place there
    bool wrapped = false;
};

std::optional<Layout> layout_of(std::int32_t flavor) {
    using abi::darwin_mcontext64;
    switch (flavor) {
    case abi::DARWIN_x86_THREAD_STATE64:
    case abi::DARWIN_x86_THREAD_STATE:
        return Layout{
            abi::DARWIN_x86_THREAD_STATE64, abi::DARWIN_x86_THREAD_STATE64_COUNT, offsetof(darwin_mcontext64, __ss),
            flavor == abi::DARWIN_x86_THREAD_STATE};
    case abi::DARWIN_x86_FLOAT_STATE64:
    case abi::DARWIN_x86_FLOAT_STATE:
        return Layout{
            abi::DARWIN_x86_FLOAT_STATE64, abi::DARWIN_x86_FLOAT_STATE64_COUNT, offsetof(darwin_mcontext64, __fs),
            flavor == abi::DARWIN_x86_FLOAT_STATE};
    case abi::DARWIN_x86_EXCEPTION_STATE64:
    case abi::DARWIN_x86_EXCEPTION_STATE:
        return Layout{
            abi::DARWIN_x86_EXCEPTION_STATE64, abi::DARWIN_x86_EXCEPTION_STATE64_COUNT,
            offsetof(darwin_mcontext64, __es), flavor == abi::DARWIN_x86_EXCEPTION_STATE};
    case abi::DARWIN_x86_DEBUG_STATE64:
    case abi::DARWIN_x86_DEBUG_STATE:  // debug registers are unreadable here; reads as none set
        return Layout{
            abi::DARWIN_x86_DEBUG_STATE64, abi::DARWIN_x86_DEBUG_STATE64_COUNT, 0,
            flavor == abi::DARWIN_x86_DEBUG_STATE};
    default: return std::nullopt;
    }
}

static_assert(sizeof(abi::darwin_x86_float_state64) == abi::DARWIN_x86_FLOAT_STATE64_COUNT * 4);

}  // namespace

Return get_state(std::int32_t flavor, std::uint32_t* state, std::uint32_t* count,
                 const abi::darwin_mcontext64& context) {
    const std::optional<Layout> layout = layout_of(flavor);
    if (!layout) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    const std::uint32_t total = layout->words + (layout->wrapped ? 2 : 0);
    if (*count < total) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (layout->wrapped) {
        const StateHeader header{layout->inner, layout->words};
        std::memcpy(state, &header, sizeof header);
        state += 2;
    }
    if (layout->inner == abi::DARWIN_x86_DEBUG_STATE64) {
        std::memset(state, 0, std::size_t{layout->words} * 4);
    } else {
        std::memcpy(state, reinterpret_cast<const std::byte*>(&context) + layout->offset,
                    std::size_t{layout->words} * 4);
    }
    *count = total;
    return abi::DARWIN_KERN_SUCCESS;
}

bool set_state(std::int32_t flavor, const std::uint32_t* state, std::uint32_t count, abi::darwin_mcontext64& context) {
    const std::optional<Layout> layout = layout_of(flavor);
    if (!layout || layout->inner == abi::DARWIN_x86_DEBUG_STATE64) return false;
    if (layout->wrapped) {
        StateHeader header{};
        if (count < 2) return false;
        std::memcpy(&header, state, sizeof header);
        if (header.flavor != layout->inner) return false;
        state += 2;
        count -= 2;
    }
    if (count < layout->words) return false;
    std::memcpy(reinterpret_cast<std::byte*>(&context) + layout->offset, state, std::size_t{layout->words} * 4);
    return true;
}

extern "C" [[gnu::visibility("hidden")]] Return nightcap_darwin_thread_state(Name thread, std::int32_t flavor,
                                                                             std::uint32_t* state, std::uint32_t* count,
                                                                             const darwin_x86_thread_state64* caller) {
    const std::optional<mach::Port> port = mach::find_port(thread);
    if (!port || port->kind != mach::Kind::kThread) return abi::DARWIN_MACH_SEND_INVALID_DEST;
    if (state == nullptr || count == nullptr) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    abi::darwin_mcontext64 context{};
    if (port->value != gettid()) {
        if (!mach::stopped_thread_state(port->value, context)) return abi::DARWIN_KERN_FAILURE;
        return get_state(flavor, state, count, context);
    }
    context.__ss = *caller;
    // Darwin's float state is the FXSAVE area behind 8 reserved bytes.
    struct alignas(16) Fx {
        std::byte area[512];
    } fx{};  // FXSAVE leaves its reserved and available bytes unwritten
    asm volatile("fxsave64 %0" : "+m"(fx));
    std::memcpy(&context.__fs.__fpu_fcw, fx.area, sizeof fx.area);
    return get_state(flavor, state, count, context);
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
