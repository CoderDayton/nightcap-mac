// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "unbound_stubs.h"

#include <sys/mman.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_set>

namespace nightcap::loader::detail {
namespace {

constexpr std::size_t kBlockSize = 64 * 1024;
constexpr std::size_t kStubSize = 32;

std::atomic<bool> g_continue{false};

// Reached by a jump from a stub, as if the stub's caller had called it.
// Returning means the import yields 0; each one is logged on its first call.
std::uint64_t unbound_import_called(const std::string* message) {
    if (!g_continue.load()) {
        std::fprintf(stderr, "nightcap: %s\n", message->c_str());
        std::fflush(stderr);
        std::abort();
    }
    static std::mutex lock;
    static std::unordered_set<const std::string*> seen;
    const std::lock_guard guard(lock);
    if (seen.insert(message).second) {
        std::fprintf(stderr, "[nightcap] unbound call, returning 0: %s\n", message->c_str());
        std::fflush(stderr);
    }
    return 0;
}

void put64(std::byte* at, std::uint64_t value) { std::memcpy(at, &value, 8); }

}

void UnboundStubs::set_continue_after_call(bool enable) { g_continue.store(enable); }

UnboundStubs::~UnboundStubs() {
    for (const Block& block : blocks_) ::munmap(block.data, kBlockSize);
}

Result<std::uintptr_t> UnboundStubs::create(std::string message) {
    // A sealed block is never made writable again: stubs after a seal start a new one.
    if (blocks_.size() == sealed_blocks_ || blocks_.back().used + kStubSize > kBlockSize) {
        void* data = ::mmap(nullptr, kBlockSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (data == MAP_FAILED) return fail(std::string("allocating stubs: ") + std::strerror(errno));
        std::memset(data, 0xcc, kBlockSize);  // int3
        blocks_.push_back(Block{static_cast<std::byte*>(data), 0});
    }
    const std::string& stored = messages_.emplace_back(std::move(message));
    Block& block = blocks_.back();
    std::byte* stub = block.data + block.used;
    block.used += kStubSize;

    // movabs rdi, &message; movabs rax, handler; jmp rax
    stub[0] = std::byte{0x48};
    stub[1] = std::byte{0xbf};
    put64(stub + 2, reinterpret_cast<std::uint64_t>(&stored));
    stub[10] = std::byte{0x48};
    stub[11] = std::byte{0xb8};
    put64(stub + 12, reinterpret_cast<std::uint64_t>(&unbound_import_called));
    stub[20] = std::byte{0xff};
    stub[21] = std::byte{0xe0};
    return reinterpret_cast<std::uintptr_t>(stub);
}

Result<void> UnboundStubs::seal() {
    for (; sealed_blocks_ < blocks_.size(); ++sealed_blocks_) {
        if (::mprotect(blocks_[sealed_blocks_].data, kBlockSize, PROT_READ | PROT_EXEC) != 0) {
            return fail(std::string("sealing stubs: ") + std::strerror(errno));
        }
    }
    return {};
}

}
