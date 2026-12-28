// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// dlopen and friends over what the Linker holds: host libraries and loaded
// Mach-O images. dlopen has the Linker load a Mach-O library it doesn't hold
// yet; one it cannot load fails with a dlerror message.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "images.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

namespace fs = std::filesystem;

constexpr int kLocal = 0x4;
constexpr int kNoLoad = 0x10;

constexpr std::intptr_t kNext = -1;
constexpr std::intptr_t kDefault = -2;
constexpr std::intptr_t kSelf = -3;
constexpr std::intptr_t kMainOnly = -5;

struct DlInfo {
    const char* fname;
    void* fbase;
    const char* sname;
    void* saddr;
};

struct Handle {
    std::string library;  // empty: the main executable
    bool global = false;
    int refs = 0;
};

std::atomic<loader::Linker*> linker{nullptr};
std::mutex lock;

// Handles live forever: a stale one from dlclose must stay readable. The
// tables are never destroyed, so exit-time code can still use them.
struct Tables {
    std::map<std::string, Handle*> by_library;
    std::set<const Handle*> known;
    std::set<std::string> interned;
};
Tables& tables() {
    static Tables* instance = new Tables;
    return *instance;
}

thread_local std::string message;
thread_local bool pending = false;

void fail(std::string text) {
    message = std::move(text);
    pending = true;
}

const char* intern(const std::string& text) {
    const std::lock_guard guard(lock);
    return tables().interned.insert(text).first->c_str();
}

// Absolute framework shorthand and bare names resolve as dyld's defaults do.
std::vector<std::string> candidates(const std::string& path) {
    std::vector<std::string> out{path};
    const auto framework = path.find(".framework/");
    if (framework != std::string::npos && path.find("/Versions/") == std::string::npos) {
        const auto slash = path.rfind('/');
        out.push_back(path.substr(0, slash) + "/Versions/A" + path.substr(slash));
    }
    if (const auto current = path.find("/Versions/Current/"); current != std::string::npos) {
        out.push_back(path.substr(0, current) + "/Versions/A/" + path.substr(current + 18));
    }
    if (path.find('/') == std::string::npos) {
        out.push_back("/usr/lib/" + path);
        out.push_back("/usr/local/lib/" + path);
    }
    if (path.ends_with("/libSystem.dylib") || path == "libSystem.dylib") {
        out.emplace_back(kLibSystemInstallName);
    }
    std::error_code ignored;
    if (const fs::path canonical = fs::weakly_canonical(path, ignored); !ignored && canonical != path) {
        out.push_back(canonical.string());
    }
    return out;
}

Handle* handle_for(const std::string& library, bool global) {
    const std::lock_guard guard(lock);
    Handle*& slot = tables().by_library[global ? "\x01main" : library];
    if (slot == nullptr) {
        slot = new Handle{library, global, 0};
        tables().known.insert(slot);
    }
    ++slot->refs;
    return slot;
}

void* dlopen_impl(const char* path, int mode) {
    loader::Linker* source = linker.load();
    if (source == nullptr) {
        fail("dlopen: no linker");
        return nullptr;
    }
    if (path == nullptr) return handle_for({}, true);
    // A Mac's default is RTLD_GLOBAL; only an explicit RTLD_LOCAL hides a library.
    const bool global = (mode & kLocal) == 0;
    for (const std::string& candidate : candidates(path)) {
        if (!source->has_library(candidate)) continue;
        if (global) source->make_global(candidate);
        return handle_for(candidate, false);
    }
    char text[32];
    std::snprintf(text, sizeof text, ", 0x%04X): ", static_cast<unsigned>(mode));
    if ((mode & kNoLoad) != 0) {
        fail(std::string("dlopen(") + path + text + "image not loaded");
        return nullptr;
    }
    const Result<std::string> loaded = source->load_library(path, global);
    {
        // Even on failure: a library whose initializers failed stays loaded. Read and stored together, so a
        // slower dlopen never puts back a shorter list.
        static std::mutex images_lock;
        const std::lock_guard guard(images_lock);
        set_loaded_images(source->images());
    }
    if (!loaded) {
        fail(std::string("dlopen(") + path + text + loaded.error().message);
        return nullptr;
    }
    return handle_for(*loaded, false);
}

int dlclose_impl(void* raw) {
    const std::lock_guard guard(lock);
    auto* handle = static_cast<Handle*>(raw);
    if (tables().known.count(handle) == 0 || handle->refs == 0) {
        fail("dlclose: invalid handle");
        return -1;
    }
    --handle->refs;
    return 0;
}

// Not inlined: RTLD_NEXT needs the Mach-O caller's return address.
[[gnu::noinline]] void* dlsym_impl(void* raw, const char* name) {
    const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const loader::Linker* source = linker.load();
    if (name == nullptr) {
        fail("dlsym: null symbol name");
        return nullptr;
    }
    if (source == nullptr) {
        fail("dlsym: no linker");
        return nullptr;
    }
    const std::string symbol = std::string("_") + name;
    std::optional<std::uintptr_t> found;
    const auto special = reinterpret_cast<std::intptr_t>(raw);
    if (special == kDefault) {
        found = source->find_symbol(symbol);
    } else if (special == kNext) {
        found = source->find_symbol_after(caller, symbol);
    } else if (special == kSelf || special == kMainOnly) {
        found = source->find_symbol_in({}, symbol);
    } else {
        const Handle* handle = nullptr;
        {
            const std::lock_guard guard(lock);
            const auto it = tables().known.find(static_cast<const Handle*>(raw));
            if (it != tables().known.end() && (*it)->refs > 0) handle = *it;
        }
        if (handle == nullptr) {
            fail("dlsym: invalid handle");
            return nullptr;
        }
        found = handle->global ? source->find_symbol(symbol) : source->find_symbol_in(handle->library, symbol);
    }
    if (!found) {
        char text[32];
        std::snprintf(text, sizeof text, "dlsym(0x%llx, ", static_cast<unsigned long long>(special));
        fail(std::string(text) + name + "): symbol not found");
        return nullptr;
    }
    return reinterpret_cast<void*>(*found);
}

const char* dlerror_impl() {
    if (!pending) return nullptr;
    pending = false;
    return message.c_str();
}

int dladdr_impl(const void* address, DlInfo* info) {
    const loader::Linker* source = linker.load();
    if (source == nullptr || info == nullptr) return 0;
    const auto found = source->describe_address(reinterpret_cast<std::uintptr_t>(address));
    if (!found) return 0;
    info->fname = intern(found->library);
    info->fbase = reinterpret_cast<void*>(found->base);
    info->sname = nullptr;
    info->saddr = nullptr;
    if (!found->symbol.empty()) {
        // dyld reports C names without the Mach-O underscore.
        info->sname = intern(found->symbol.front() == '_' ? found->symbol.substr(1) : found->symbol);
        info->saddr = reinterpret_cast<void*>(found->symbol_address);
    }
    return 1;
}

}  // namespace

void set_linker(loader::Linker* source) { linker.store(source); }

std::optional<loader::AddressInfo> describe_address(std::uintptr_t address) {
    const loader::Linker* source = linker.load();
    if (source == nullptr) return std::nullopt;
    return source->describe_address(address);
}

std::optional<loader::UnwindSections> find_unwind_sections(std::uintptr_t address) {
    const loader::Linker* source = linker.load();
    if (source == nullptr) return std::nullopt;
    return source->find_unwind_sections(address);
}

std::optional<std::uintptr_t> find_loaded_symbol(std::string_view name, bool* known) {
    const loader::Linker* source = linker.load();
    *known = source != nullptr;
    return source != nullptr ? source->find_symbol(name) : std::nullopt;
}

void register_dl(loader::HostLibrary& library) {
    define(library, "_dlopen", &dlopen_impl);
    define(library, "_dlclose", &dlclose_impl);
    define(library, "_dlsym", &dlsym_impl);
    define(library, "_dlerror", &dlerror_impl);
    define(library, "_dladdr", &dladdr_impl);
}

}  // namespace nightcap::darwin
