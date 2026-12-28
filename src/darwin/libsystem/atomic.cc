// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// OSAtomic, compiler-rt's generic __atomic_load/__atomic_store and the stack
// probe. Generic atomics are what the compiler emits for sizes it can't do
// inline, so those take a lock striped by address; the sizes it inlines stay
// lock-free here too, or client code and these calls would not exclude each
// other.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "registry.h"

extern "C" void nightcap_chkstk_darwin();

// rax holds the frame size. Touch one byte per page from the caller's stack
// pointer down, so a guard page faults in order; every register survives.
asm(R"(
    .text
    .p2align 4
    .globl nightcap_chkstk_darwin
    .hidden nightcap_chkstk_darwin
    .type nightcap_chkstk_darwin, @function
nightcap_chkstk_darwin:
    endbr64
    pushq %rax
    pushq %rcx
    leaq 24(%rsp), %rcx
1:
    cmpq $0x1000, %rax
    jb 2f
    subq $0x1000, %rcx
    testb %al, (%rcx)
    subq $0x1000, %rax
    jmp 1b
2:
    subq %rax, %rcx
    testb %al, (%rcx)
    popq %rcx
    popq %rax
    ret
    .size nightcap_chkstk_darwin, .-nightcap_chkstk_darwin
)");

namespace nightcap::darwin {
namespace {

std::int64_t os_atomic_add64(std::int64_t amount, std::int64_t* value) {
    return __atomic_add_fetch(value, amount, __ATOMIC_SEQ_CST);
}

std::int64_t os_atomic_increment64(std::int64_t* value) { return __atomic_add_fetch(value, 1, __ATOMIC_SEQ_CST); }
std::int64_t os_atomic_decrement64(std::int64_t* value) { return __atomic_sub_fetch(value, 1, __ATOMIC_SEQ_CST); }

bool os_atomic_compare_and_swap64(std::int64_t expected, std::int64_t desired, std::int64_t* value) {
    return __atomic_compare_exchange_n(value, &expected, desired, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

constexpr std::size_t kStripes = 64;
std::atomic_flag stripes[kStripes];

class StripeLock {
public:
    explicit StripeLock(const void* address)
        : flag_(stripes[(reinterpret_cast<std::uintptr_t>(address) >> 4) % kStripes]) {
        while (flag_.test_and_set(std::memory_order_acquire)) flag_.wait(true, std::memory_order_relaxed);
    }
    ~StripeLock() {
        flag_.clear(std::memory_order_release);
        flag_.notify_one();
    }
    StripeLock(const StripeLock&) = delete;
    StripeLock& operator=(const StripeLock&) = delete;

private:
    std::atomic_flag& flag_;
};

bool inline_size(std::size_t size, const void* address) {
    const bool power = size == 1 || size == 2 || size == 4 || size == 8 || size == 16;
    return power && reinterpret_cast<std::uintptr_t>(address) % size == 0;
}

// compiler-rt does aligned 16-byte objects with cmpxchg16b, which every Mac CPU has, and so do clients that inline
// them. Written out so GCC can't hand it to libatomic.
struct alignas(16) Pair {
    std::uint64_t low, high;
};

bool exchange16(void* address, Pair& expected, const Pair& desired) {
    bool swapped;
    asm volatile("lock cmpxchg16b %[mem]"
                 : "=@ccz"(swapped), [mem] "+m"(*static_cast<Pair*>(address)), "+a"(expected.low), "+d"(expected.high)
                 : "b"(desired.low), "c"(desired.high)
                 : "memory");
    return swapped;
}

void load16(const void* source, void* dest) {
    Pair seen{};
    exchange16(const_cast<void*>(source), seen, seen);
    std::memcpy(dest, &seen, sizeof seen);
}

void store16(void* dest, const void* source) {
    Pair wanted;
    std::memcpy(&wanted, source, sizeof wanted);
    Pair seen{};
    while (!exchange16(dest, seen, wanted)) {
    }
}

template <typename T>
void load_as(const void* source, void* dest) {
    const T value = __atomic_load_n(static_cast<const T*>(source), __ATOMIC_SEQ_CST);
    std::memcpy(dest, &value, sizeof value);
}

template <typename T>
void store_as(void* dest, const void* source) {
    T value;
    std::memcpy(&value, source, sizeof value);
    __atomic_store_n(static_cast<T*>(dest), value, __ATOMIC_SEQ_CST);
}

// Every order runs as seq_cst, which satisfies any the caller asks for.
void generic_load(std::size_t size, const void* source, void* dest, int) {
    if (inline_size(size, source)) {
        switch (size) {
        case 1: return load_as<std::uint8_t>(source, dest);
        case 2: return load_as<std::uint16_t>(source, dest);
        case 4: return load_as<std::uint32_t>(source, dest);
        case 8: return load_as<std::uint64_t>(source, dest);
        default: return load16(source, dest);
        }
    }
    const StripeLock lock(source);
    std::memcpy(dest, source, size);
}

void generic_store(std::size_t size, void* dest, const void* source, int) {
    if (inline_size(size, dest)) {
        switch (size) {
        case 1: return store_as<std::uint8_t>(dest, source);
        case 2: return store_as<std::uint16_t>(dest, source);
        case 4: return store_as<std::uint32_t>(dest, source);
        case 8: return store_as<std::uint64_t>(dest, source);
        default: return store16(dest, source);
        }
    }
    const StripeLock lock(dest);
    std::memcpy(dest, source, size);
}

}

void register_atomic(loader::HostLibrary& library) {
    define(library, "_OSAtomicAdd64", &os_atomic_add64);
    define(library, "_OSAtomicIncrement64", &os_atomic_increment64);
    define(library, "_OSAtomicDecrement64", &os_atomic_decrement64);
    define(library, "_OSAtomicCompareAndSwap64", &os_atomic_compare_and_swap64);
    define(library, "___atomic_load", &generic_load);
    define(library, "___atomic_store", &generic_store);
    define(library, "____chkstk_darwin", &nightcap_chkstk_darwin);
}

}
