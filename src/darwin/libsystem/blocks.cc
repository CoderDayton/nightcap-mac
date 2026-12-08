// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// The Blocks runtime: block and __block heap copies, refcounted in their
// flags word as on Darwin, and the copy/dispose helpers' field calls.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "nightcap/darwin/dispatch.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

// Block_private.h flag bits.
constexpr std::int32_t kDeallocating = 0x0001;
constexpr std::int32_t kRefcountMask = 0xfffe;
constexpr std::int32_t kNeedsFree = 1 << 24;
constexpr std::int32_t kHasCopyDispose = 1 << 25;
constexpr std::int32_t kIsGlobal = 1 << 28;
constexpr std::int32_t kByrefLayoutExtended = 1 << 28;

// _Block_object_assign field kinds.
constexpr int kFieldObject = 3;
constexpr int kFieldBlock = 7;
constexpr int kFieldByref = 8;
constexpr int kFieldWeak = 16;
constexpr int kByrefCaller = 128;
constexpr int kFieldKinds = kFieldObject | kFieldBlock | kFieldByref | kFieldWeak | kByrefCaller;

struct Descriptor {
    unsigned long reserved;
    unsigned long size;
    void (*copy)(void* dst, const void* src);
    void (*dispose)(const void*);
};

struct Block {
    void* isa;
    std::int32_t flags;
    std::int32_t reserved;
    void (*invoke)(void*);
    Descriptor* descriptor;
};

struct Byref {
    void* isa;
    Byref* forwarding;
    std::int32_t flags;
    std::uint32_t size;
    // Present with kHasCopyDispose, then a layout word with kByrefLayoutExtended.
    void (*keep)(Byref* dst, Byref* src);
    void (*destroy)(Byref*);
    const void* layout;
};
constexpr std::size_t kByrefHeader = offsetof(Byref, keep);

// The isa classes. Darwin declares them void*[32]; nothing reads inside.
void* g_stack_block_class[32];
void* g_global_block_class[32];
void* g_malloc_block_class[32];

struct HostBlock {
    Block header;
    void* context;
    void (*free_context)(void*);
};

void host_block_dispose(const void* raw) {
    const auto* block = static_cast<const HostBlock*>(raw);
    if (block->free_context != nullptr) block->free_context(block->context);
}

Descriptor g_host_block_descriptor{0, sizeof(HostBlock), nullptr, host_block_dispose};

std::atomic_ref<std::int32_t> flags_of(std::int32_t& flags) { return std::atomic_ref<std::int32_t>(flags); }

// A refcount at the mask is latched: it never moves again.
void increment(std::int32_t& word) {
    auto flags = flags_of(word);
    std::int32_t old = flags.load(std::memory_order_relaxed);
    while ((old & kRefcountMask) != kRefcountMask) {
        if (flags.compare_exchange_weak(old, old + 2, std::memory_order_relaxed)) return;
    }
}

// True when this drop was the last reference.
bool decrement(std::int32_t& word) {
    auto flags = flags_of(word);
    std::int32_t old = flags.load(std::memory_order_relaxed);
    for (;;) {
        const std::int32_t count = old & kRefcountMask;
        if (count == kRefcountMask || count == 0) return false;
        const std::int32_t next = count == 2 ? ((old & ~kRefcountMask) | kDeallocating) : old - 2;
        if (flags.compare_exchange_weak(old, next, std::memory_order_acq_rel)) return count == 2;
    }
}

void default_retain(const void* object) {
    if (is_dispatch_object(object)) retain_object(object);
}

void default_release(const void* object) {
    if (is_dispatch_object(object)) release_object(object);
}

std::atomic<BlockObjectHook> retain_hook{default_retain};
std::atomic<BlockObjectHook> release_hook{default_release};

Byref* byref_copy(Byref* source) {
    Byref* current = source->forwarding;
    if ((flags_of(current->flags).load(std::memory_order_relaxed) & kRefcountMask) == 0) {
        auto* copy = static_cast<Byref*>(std::malloc(source->size));
        if (copy == nullptr) {
            std::fputs("nightcap: out of memory copying a __block variable\n", stderr);
            std::abort();
        }
        copy->isa = nullptr;
        // One reference for the block, one for the variable's own scope.
        copy->flags = (source->flags & ~kRefcountMask) | kNeedsFree | 4;
        copy->forwarding = copy;
        copy->size = source->size;
        source->forwarding = copy;
        if ((source->flags & kHasCopyDispose) != 0) {
            // The keep helper copies the variable itself.
            copy->keep = source->keep;
            copy->destroy = source->destroy;
            if ((source->flags & kByrefLayoutExtended) != 0) copy->layout = source->layout;
            source->keep(copy, source);
        } else {
            std::memmove(reinterpret_cast<char*>(copy) + kByrefHeader,
                         reinterpret_cast<const char*>(source) + kByrefHeader, source->size - kByrefHeader);
        }
        return copy;
    }
    if ((current->flags & kNeedsFree) != 0) increment(current->flags);
    return current;
}

void byref_release(Byref* byref) {
    byref = byref->forwarding;
    if ((byref->flags & kNeedsFree) == 0) return;
    if (!decrement(byref->flags)) return;
    if ((byref->flags & kHasCopyDispose) != 0) byref->destroy(byref);
    std::free(byref);
}

void block_object_assign(void* destination, const void* object, int flags) {
    auto* out = static_cast<const void**>(destination);
    switch (flags & kFieldKinds) {
    case kFieldObject:
        retain_hook.load(std::memory_order_relaxed)(object);
        *out = object;
        break;
    case kFieldBlock: *out = block_copy(object); break;
    case kFieldByref:
    case kFieldByref | kFieldWeak: *out = byref_copy(static_cast<Byref*>(const_cast<void*>(object))); break;
    default: *out = object; break;  // the kByrefCaller kinds: a plain store
    }
}

void block_object_dispose(const void* object, int flags) {
    switch (flags & kFieldKinds) {
    case kFieldObject: release_hook.load(std::memory_order_relaxed)(object); break;
    case kFieldBlock: block_release(object); break;
    case kFieldByref:
    case kFieldByref | kFieldWeak: byref_release(static_cast<Byref*>(const_cast<void*>(object))); break;
    default: break;
    }
}

}  // namespace

void* block_copy(const void* raw) {
    if (raw == nullptr) return nullptr;
    auto* block = static_cast<Block*>(const_cast<void*>(raw));
    const std::int32_t flags = flags_of(block->flags).load(std::memory_order_relaxed);
    if ((flags & kNeedsFree) != 0) {
        increment(block->flags);
        return block;
    }
    if ((flags & kIsGlobal) != 0) return block;
    auto* copy = static_cast<Block*>(std::malloc(block->descriptor->size));
    if (copy == nullptr) return nullptr;
    std::memcpy(copy, block, block->descriptor->size);
    copy->flags = (flags & ~(kRefcountMask | kDeallocating)) | kNeedsFree | 2;
    copy->isa = g_malloc_block_class;
    if ((flags & kHasCopyDispose) != 0) block->descriptor->copy(copy, block);
    return copy;
}

void block_release(const void* raw) {
    if (raw == nullptr) return;
    auto* block = static_cast<Block*>(const_cast<void*>(raw));
    if ((flags_of(block->flags).load(std::memory_order_relaxed) & kNeedsFree) == 0) return;
    if (!decrement(block->flags)) return;
    if ((block->flags & kHasCopyDispose) != 0) block->descriptor->dispose(block);
    std::free(block);
}

void* make_host_block(void* invoke, void* context, void (*free_context)(void* context)) {
    if (invoke == nullptr) return nullptr;
    auto* block = static_cast<HostBlock*>(std::calloc(1, sizeof(HostBlock)));
    if (block == nullptr) return nullptr;
    block->header.isa = g_malloc_block_class;
    block->header.flags = kNeedsFree | kHasCopyDispose | 2;
    block->header.invoke = reinterpret_cast<void (*)(void*)>(invoke);
    block->header.descriptor = &g_host_block_descriptor;
    block->context = context;
    block->free_context = free_context;
    return block;
}

void* host_block_context(const void* raw) {
    if (raw == nullptr) return nullptr;
    const auto* block = static_cast<const HostBlock*>(raw);
    return block->header.descriptor == &g_host_block_descriptor ? block->context : nullptr;
}

bool is_block_object(const void* object) {
    if (object == nullptr || (reinterpret_cast<std::uintptr_t>(object) & 1) != 0) return false;
    void* const isa = *static_cast<void* const*>(object);
    return isa == g_stack_block_class || isa == g_global_block_class || isa == g_malloc_block_class;
}

void set_block_object_hooks(BlockObjectHook retain, BlockObjectHook release) {
    retain_hook.store(retain != nullptr ? retain : default_retain);
    release_hook.store(release != nullptr ? release : default_release);
}

void register_blocks(loader::HostLibrary& library) {
    define(library, "__Block_object_assign", &block_object_assign);
    define(library, "__Block_object_dispose", &block_object_dispose);
    define(library, "__NSConcreteStackBlock", &g_stack_block_class);
    define(library, "__NSConcreteGlobalBlock", &g_global_block_class);
}

}  // namespace nightcap::darwin
