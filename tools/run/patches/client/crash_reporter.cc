// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Crash reporter: the client quits at start when it can't run Roblox's Mac crash reporter, which
// can't run here. This swaps it for one that does nothing.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>

#include "patches/patches.h"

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

constexpr std::int16_t kCrashInit[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53, 0x48, 0x81, 0xec, X,    X,
                                       0x00, 0x00, 0x48, 0x89, 0xfe, 0xc7, 0x45, 0xec, 0x05, 0x00, 0x00, 0x00,
                                       0x48, 0x8d, 0x9d, X,    X,    0xff, 0xff, 0x48, 0x89, 0xdf, 0xe8};
constexpr std::size_t kCrashHandleStoreReach = 0x100;
constexpr std::int16_t kHandleStore[] = {0x4c, 0x89, 0x35, X, X, X, X, 0x4d, 0x85, 0xf6};

bool find_crash_handle(const unsigned char* function) {
    for (const unsigned char* store = function + std::size(kCrashInit); store < function + kCrashHandleStoreReach;
         ++store) {
        if (!matches(kHandleStore, store)) continue;
        g_crash_handle = reinterpret_cast<void***>(const_cast<unsigned char*>(rel32_target(store, 3, 7)));
        return true;
    }
    return false;
}

}

unsigned char* locate_crash_init(std::span<unsigned char> text) {
    const std::optional<std::size_t> match = find_unique(text, kCrashInit);
    return match ? text.data() + *match : nullptr;
}

void install_inert_crash_reporter(std::uintptr_t header_address) {
    PatchLog log("inert crash reporter");
    unsigned char* init = locate_crash_init(text_section(header_address));
    log.searched();
    if (init == nullptr || !find_crash_handle(init)) return log.skipped();
    log.jump(init, reinterpret_cast<const void*>(&install_inert_crash_handle));
}

}
