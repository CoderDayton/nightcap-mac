// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#define NIGHTCAP_AIR_LLVM_TABLE
#include "llvm.h"

#include <dlfcn.h>

#include <mutex>
#include <string>

namespace nightcap::air::llvm {

#define NIGHTCAP_LLVM_DEFINE(name) decltype(&::name) name = nullptr;
NIGHTCAP_LLVM_FUNCTIONS(NIGHTCAP_LLVM_DEFINE)
#undef NIGHTCAP_LLVM_DEFINE

namespace {

// Local: our symbols stay out of the global scope a driver's LLVM resolves against. Deep: ours resolve inside this
// copy first, even if a driver's LLVM was loaded globally.
constexpr int kOpenFlags = RTLD_NOW | RTLD_LOCAL | RTLD_DEEPBIND;

Result<void> LoadOnce() {
    // The name finds a bundled or system copy; the build's own path is for systems without a library search path.
    void* library = dlopen(NIGHTCAP_LLVM_SONAME, kOpenFlags);
    if (library == nullptr) library = dlopen(NIGHTCAP_LLVM_PATH, kOpenFlags);
    if (library == nullptr) {
        const char* reason = dlerror();
        return fail(std::string("cannot load " NIGHTCAP_LLVM_SONAME ": ") + (reason != nullptr ? reason : "unknown"));
    }
#define NIGHTCAP_LLVM_RESOLVE(name)                                 \
    name = reinterpret_cast<decltype(name)>(dlsym(library, #name)); \
    if (name == nullptr) return fail(NIGHTCAP_LLVM_SONAME " has no " #name);
    NIGHTCAP_LLVM_FUNCTIONS(NIGHTCAP_LLVM_RESOLVE)
#undef NIGHTCAP_LLVM_RESOLVE
    return {};
}

}

Result<void> Load() {
    static std::once_flag once;
    static Result<void> outcome;
    std::call_once(once, [] { outcome = LoadOnce(); });
    return outcome;
}

}  // namespace nightcap::air::llvm
