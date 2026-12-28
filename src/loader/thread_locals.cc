// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "thread_locals.h"

#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

#define NIGHTCAP_TLV_CACHED_SLOTS 64
#define NIGHTCAP_TLV_TEXT(x) NIGHTCAP_TLV_TEXT_(x)
#define NIGHTCAP_TLV_TEXT_(x) #x

constexpr std::uint64_t kCachedSlots = NIGHTCAP_TLV_CACHED_SLOTS;

struct TlvCacheEntry {
    std::uint64_t tag;
    void* block;
};
static_assert(sizeof(TlvCacheEntry) == 16 && offsetof(TlvCacheEntry, block) == 8);

extern "C" {
__attribute__((visibility("hidden"),
               tls_model("initial-exec"))) thread_local TlvCacheEntry nightcap_tlv_cache[kCachedSlots];
}

namespace nightcap::loader::detail {

struct TlvKey {
    std::uint64_t slot;
    std::uint64_t tag;
};
static_assert(offsetof(TlvKey, slot) == 0 && offsetof(TlvKey, tag) == 8);

class SlotPool {
public:
    std::uint64_t take() {
        const std::lock_guard lock(mutex_);
        if (!free_.empty()) {
            const std::uint64_t slot = free_.back();
            free_.pop_back();
            return slot;
        }
        return next_ < kCachedSlots ? next_++ : kCachedSlots;
    }

    void give(std::uint64_t slot) {
        if (slot >= kCachedSlots) return;
        const std::lock_guard lock(mutex_);
        free_.push_back(slot);
    }

private:
    std::mutex mutex_;
    std::vector<std::uint64_t> free_;
    std::uint64_t next_ = 0;
};

SlotPool& slot_pool() {
    static auto* pool = new SlotPool;
    return *pool;
}

std::atomic<std::uint64_t> g_next_tag{1};

// Each block is prefixed by `alignment` bytes whose last 8 hold the owning
// Template, so the pthread key destructor can find it from the block alone.
struct ThreadLocals::Template : TlvKey {
    Template() : TlvKey{slot_pool().take(), g_next_tag.fetch_add(1)} {}
    ~Template() { slot_pool().give(slot); }
    Template(const Template&) = delete;
    Template& operator=(const Template&) = delete;

    pthread_key_t key{};
    const std::byte* initial = nullptr;  // in the mapped image
    std::size_t size = 0;
    std::size_t alignment = 16;
    std::mutex mutex;
    std::unordered_set<std::byte*> live;

    std::byte* allocate() {
        const std::size_t rounded = (size + alignment - 1) / alignment * alignment;
        auto* base = static_cast<std::byte*>(std::aligned_alloc(alignment, alignment + std::max(rounded, alignment)));
        if (base == nullptr) std::abort();
        std::byte* block = base + alignment;
        Template* self = this;
        std::memcpy(block - sizeof self, &self, sizeof self);
        if (size > 0) std::memcpy(block, initial, size);
        const std::lock_guard lock(mutex);
        live.insert(block);
        return block;
    }

    void release(std::byte* block) {
        {
            const std::lock_guard lock(mutex);
            live.erase(block);
        }
        std::free(block - alignment);
    }

    static void thread_exited(void* value) {
        auto* block = static_cast<std::byte*>(value);
        Template* owner = nullptr;
        std::memcpy(&owner, block - sizeof owner, sizeof owner);
        if (owner->slot < kCachedSlots && nightcap_tlv_cache[owner->slot].tag == owner->tag) {
            nightcap_tlv_cache[owner->slot] = {};
        }
        owner->release(block);
    }
};

namespace {

struct Descriptor {
    std::uint64_t thunk;
    std::uint64_t key;
    std::uint64_t offset;
};
static_assert(sizeof(Descriptor) == 24);

}

extern "C" __attribute__((visibility("hidden"))) void* nightcap_tlv_resolve(Descriptor* descriptor) {
    auto* image = static_cast<ThreadLocals::Template*>(reinterpret_cast<TlvKey*>(descriptor->key));
    void* block = pthread_getspecific(image->key);
    if (block == nullptr) {
        block = image->allocate();
        pthread_setspecific(image->key, block);
    }
    if (image->slot < kCachedSlots) nightcap_tlv_cache[image->slot] = {image->tag, block};
    return static_cast<std::byte*>(block) + descriptor->offset;
}

extern "C" void nightcap_tlv_get_addr();

// Darwin's thunk contract (clang's TLS call convention on x86-64): only
// %rax, %rdi and flags may change, so the caller-saved GPRs the C++ resolver
// may clobber are saved here. Seven pushes realign the stack to 16 bytes.
asm(R"(
  .text
  .p2align 4
  .globl nightcap_tlv_get_addr
  .hidden nightcap_tlv_get_addr
  .type nightcap_tlv_get_addr, @function
nightcap_tlv_get_addr:
  movq 8(%rdi), %rax
  pushq %rcx
  movq (%rax), %rcx
  cmpq $)" NIGHTCAP_TLV_TEXT(NIGHTCAP_TLV_CACHED_SLOTS) R"(, %rcx
  jae 1f
  shlq $4, %rcx
  addq nightcap_tlv_cache@gottpoff(%rip), %rcx
  movq 8(%rax), %rax
  cmpq %fs:(%rcx), %rax
  jne 1f
  movq %fs:8(%rcx), %rax
  popq %rcx
  addq 16(%rdi), %rax
  ret
1:
  pushq %rdx
  pushq %rsi
  pushq %r8
  pushq %r9
  pushq %r10
  pushq %r11
  call nightcap_tlv_resolve
  popq %r11
  popq %r10
  popq %r9
  popq %r8
  popq %rsi
  popq %rdx
  popq %rcx
  ret
  .size nightcap_tlv_get_addr, . - nightcap_tlv_get_addr
)");

ThreadLocals::ThreadLocals() = default;

// After pthread_key_delete, exiting threads skip the key destructor, so the
// blocks of threads still alive are freed here.
ThreadLocals::~ThreadLocals() { truncate(0); }

void ThreadLocals::truncate(std::size_t count) {
    while (templates_.size() > count) {
        Template& image = *templates_.back();
        pthread_key_delete(image.key);
        {
            const std::lock_guard lock(image.mutex);
            for (std::byte* block : image.live) std::free(block - image.alignment);
            image.live.clear();
        }
        templates_.pop_back();
    }
}

Result<void> ThreadLocals::register_image(const macho::Image& image, const SegmentMapping& mapping) {
    std::vector<const macho::Section*> descriptors;
    std::uint64_t start = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t end = 0;
    std::size_t alignment = 16;
    for (const macho::Segment& segment : image.segments) {
        for (const macho::Section& section : segment.sections) {
            switch (section.type()) {
            case macho::section_type::kThreadLocalVariables: descriptors.push_back(&section); break;
            case macho::section_type::kThreadLocalRegular:
            case macho::section_type::kThreadLocalZeroFill:
                start = std::min(start, section.address);
                end = std::max(end, section.address + section.size);
                if (section.alignment_log2 > 12) return fail("thread-local section aligned past a page");
                alignment = std::max(alignment, std::size_t{1} << section.alignment_log2);
                break;
            case macho::section_type::kThreadLocalInitFunctionPointers:
                return fail("thread-local initializer sections are not supported");
            default: break;
            }
        }
    }
    if (descriptors.empty()) return {};

    auto entry = std::make_unique<Template>();
    if (start < end) {
        entry->initial = reinterpret_cast<const std::byte*>(mapping.live(start));
        entry->size = static_cast<std::size_t>(end - start);
        if (!mapping.contains(mapping.live(start), entry->size)) return fail("thread-local template is not mapped");
    }
    entry->alignment = alignment;

    // Every check comes before the key and the first write, so a failure leaves nothing behind.
    std::vector<std::span<Descriptor>> tables;
    for (const macho::Section* section : descriptors) {
        if (section->size % sizeof(Descriptor) != 0) return fail("__thread_vars size is not a multiple of 24");
        const std::uintptr_t first = mapping.live(section->address);
        if (!mapping.contains(first, static_cast<std::size_t>(section->size))) {
            return fail("__thread_vars is not mapped");
        }
        const std::span items(reinterpret_cast<Descriptor*>(first), section->size / sizeof(Descriptor));
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (items[i].offset >= std::max<std::size_t>(entry->size, 1)) {
                return fail("thread-local descriptor " + std::to_string(i) + " points past the template");
            }
        }
        tables.push_back(items);
    }
    if (pthread_key_create(&entry->key, &Template::thread_exited) != 0) return fail("pthread_key_create failed");
    for (const std::span<Descriptor> items : tables) {
        for (std::size_t i = 0; i < items.size(); ++i) {
            items[i].thunk = reinterpret_cast<std::uint64_t>(&nightcap_tlv_get_addr);
            items[i].key = reinterpret_cast<std::uint64_t>(static_cast<TlvKey*>(entry.get()));
        }
    }
    templates_.push_back(std::move(entry));
    return {};
}

}
