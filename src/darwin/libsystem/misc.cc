// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <dlfcn.h>
#include <pthread.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "identity.h"
#include "images.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

// os_log is a sink: the client's one caller (Chromium logging) also writes to
// stderr. Default, error and fault are enabled, as Darwin's defaults have it.

struct OsLog {
    std::string subsystem;
    std::string category;
};

constexpr std::uint8_t kLogInfo = 0x01;
constexpr std::uint8_t kLogDebug = 0x02;

OsLog default_log;

std::mutex logs_lock;
// Interned and never freed, so os_release has nothing to do.
auto& logs = *new std::map<std::pair<std::string, std::string>, std::unique_ptr<OsLog>>;

OsLog* darwin_os_log_create(const char* subsystem, const char* category) {
    std::pair<std::string, std::string> key{subsystem != nullptr ? subsystem : "", category != nullptr ? category : ""};
    const std::lock_guard guard(logs_lock);
    std::unique_ptr<OsLog>& log = logs[key];
    if (log == nullptr) log = std::make_unique<OsLog>(OsLog{std::move(key.first), std::move(key.second)});
    return log.get();
}

bool darwin_os_log_type_enabled(const OsLog* log, std::uint8_t type) {
    return log != nullptr && type != kLogInfo && type != kLogDebug;
}

void darwin_os_log_impl(void*, OsLog*, std::uint8_t, const char*, std::uint8_t*, std::uint32_t) {}

void darwin_os_release(void*) {}
void* darwin_os_retain(void* object) { return object; }

// Activities only label logs, which go nowhere. One shared object stands for
// every activity; its address is also OS_ACTIVITY_CURRENT.
struct OsActivity {
    std::uint64_t unused;
};
OsActivity activity_current{};

void* darwin_os_activity_create(void*, const char*, void*, std::uint32_t) { return &activity_current; }

struct OsActivityScope {
    std::uint64_t opaque[2];
};

void darwin_os_activity_scope_enter(void*, OsActivityScope* state) {
    if (state != nullptr) *state = {};
}

void darwin_os_activity_scope_leave(OsActivityScope*) {}

struct StackBounds {
    std::uintptr_t low = 0;
    std::uintptr_t high = 0;
};

thread_local StackBounds stack_bounds;

StackBounds thread_stack() {
    if (stack_bounds.high != 0) return stack_bounds;
    StackBounds found{1, 1};
    pthread_attr_t attributes;
    if (pthread_getattr_np(pthread_self(), &attributes) == 0) {
        void* base = nullptr;
        std::size_t size = 0;
        if (pthread_attr_getstack(&attributes, &base, &size) == 0) {
            found.low = reinterpret_cast<std::uintptr_t>(base);
            found.high = found.low + size;
        }
        pthread_attr_destroy(&attributes);
    }
    stack_bounds = found;
    return found;
}

// Walks frame pointers, as Darwin does: Mach-O frames have no unwind tables
// the host knows. It stays inside this thread's stack, so on a fiber stack it
// stops at once, as Darwin's does.
__attribute__((noinline, no_sanitize("address"))) int darwin_backtrace(void** buffer, int size) {
    if (buffer == nullptr || size <= 0) return 0;
    const StackBounds stack = thread_stack();
    if (stack.high - stack.low < 2 * sizeof(std::uintptr_t)) return 0;  // bounds unknown
    auto frame = reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
    int count = 0;
    while (count < size) {
        if (frame < stack.low || frame > stack.high - 2 * sizeof(std::uintptr_t) || frame % 16 != 0) break;
        const auto* slots = reinterpret_cast<const std::uintptr_t*>(frame);
        const std::uintptr_t next = slots[0];
        const std::uintptr_t pc = slots[1];
        if (pc == 0) break;
        buffer[count++] = reinterpret_cast<void*>(pc);
        if (next <= frame) break;
        frame = next;
    }
    return count;
}

// Darwin's line: index, image, address, symbol + offset. Mach-O frames are
// named from the loaded images' exports, host frames by the host's dladdr.
std::string frame_line(int index, const void* address) {
    const auto pc = reinterpret_cast<std::uintptr_t>(address);
    const char* image = "???";
    std::string image_name;
    std::string symbol;
    std::uintptr_t offset = 0;
    Dl_info info{};
    if (const auto macho = describe_address(pc); macho && macho->base != 0) {
        const auto slash = macho->library.rfind('/');
        image_name = slash == std::string::npos ? macho->library : macho->library.substr(slash + 1);
        image = image_name.c_str();
        if (!macho->symbol.empty()) {
            symbol = macho->symbol.front() == '_' ? macho->symbol.substr(1) : macho->symbol;
            offset = pc - macho->symbol_address;
        } else {
            symbol = image_name;
            offset = pc - macho->base;
        }
    } else if (dladdr(address, &info) != 0) {
        if (info.dli_fname != nullptr && *info.dli_fname != '\0') {
            const char* slash = std::strrchr(info.dli_fname, '/');
            image = slash != nullptr ? slash + 1 : info.dli_fname;
        }
        if (info.dli_sname != nullptr) {
            symbol = info.dli_sname;
            offset = pc - reinterpret_cast<std::uintptr_t>(info.dli_saddr);
        } else if (info.dli_fbase != nullptr) {
            offset = pc - reinterpret_cast<std::uintptr_t>(info.dli_fbase);
            symbol = image;
        }
    }
    char text[64];
    if (symbol.empty()) {
        std::snprintf(text, sizeof text, "0x%lx", static_cast<unsigned long>(pc));
        symbol = text;
    }
    const int length =
        std::snprintf(nullptr, 0, "%-4d%-35s 0x%016lx %s + %lu", index, image, static_cast<unsigned long>(pc),
                      symbol.c_str(), static_cast<unsigned long>(offset));
    std::string line(static_cast<std::size_t>(length > 0 ? length : 0), '\0');
    std::snprintf(line.data(), line.size() + 1, "%-4d%-35s 0x%016lx %s + %lu", index, image,
                  static_cast<unsigned long>(pc), symbol.c_str(), static_cast<unsigned long>(offset));
    return line;
}

// One host malloc block, pointers then strings, freed with a single free().
char** darwin_backtrace_symbols(void* const* buffer, int size) {
    if (buffer == nullptr || size <= 0) return nullptr;
    const auto count = static_cast<std::size_t>(size);
    std::unique_ptr<std::string[]> lines(new std::string[count]);
    std::size_t total = count * sizeof(char*);
    for (std::size_t i = 0; i < count; ++i) {
        lines[i] = frame_line(static_cast<int>(i), buffer[i]);
        total += lines[i].size() + 1;
    }
    auto** result = static_cast<char**>(std::malloc(total));
    if (result == nullptr) return nullptr;
    char* text = reinterpret_cast<char*>(result + count);
    for (std::size_t i = 0; i < count; ++i) {
        result[i] = text;
        std::memcpy(text, lines[i].c_str(), lines[i].size() + 1);
        text += lines[i].size() + 1;
    }
    return result;
}

// x86 keeps instruction caches coherent.
void darwin_sys_icache_invalidate(void*, std::size_t) {}

// Darwin's struct __res_state, which libresolv's res_9_init fills; nothing
// here does yet, so nscount (offset 0x10) stays 0 and the client's
// name-server loop finds none. Larger than Darwin's struct.
struct ResState {
    std::int32_t retrans;
    std::int32_t retry;
    std::uint64_t options;
    std::int32_t nscount;
    std::uint8_t nsaddr_list[3][16];
    std::uint8_t rest[1024 - 68];
};
static_assert(offsetof(ResState, nscount) == 0x10 && offsetof(ResState, nsaddr_list) == 0x14);

ResState res_state{};

// Mach-O C++ thread_local destructors. They run from a host thread_local's
// destructor: glibc runs those before pthread key destructors, and the
// loader frees a thread's TLV blocks from a key destructor, so the objects
// are still there. glibc's exit runs them for the main thread too.
struct Terminator {
    void (*function)(void*);
    void* object;
};

struct Terminators {
    Terminator* items;
    std::size_t count;
    std::size_t capacity;
};

// Trivially destructible, so it stays usable while Drain runs.
thread_local Terminators terminators{};

struct Drain {
    ~Drain() {
        // Last registered runs first; a destructor may register more.
        while (terminators.count > 0) {
            const Terminator next = terminators.items[--terminators.count];
            next.function(next.object);
        }
        std::free(terminators.items);
        terminators = {};
    }
};

thread_local Drain drain;

void darwin_tlv_atexit(void (*function)(void*), void* object) {
    static_cast<void>(&drain);
    if (terminators.count == terminators.capacity) {
        const std::size_t capacity = terminators.capacity == 0 ? 8 : terminators.capacity * 2;
        auto* grown = static_cast<Terminator*>(std::realloc(terminators.items, capacity * sizeof(Terminator)));
        if (grown == nullptr) std::abort();
        terminators.items = grown;
        terminators.capacity = capacity;
    }
    terminators.items[terminators.count++] = Terminator{function, object};
}

// What @available calls: true when the OS is at least every macOS version asked
// for. Versions are major<<16 | minor<<8 | patch; platform 1 is macOS.
struct BuildVersion {
    std::uint32_t platform;
    std::uint32_t version;
};

bool darwin_availability_version_check(std::uint32_t count, const BuildVersion* versions) {
    unsigned major = 0, minor = 0, patch = 0;
    std::sscanf(identity::kProductVersion, "%u.%u.%u", &major, &minor, &patch);
    const std::uint32_t current = major << 16 | minor << 8 | patch;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (versions[i].platform == 1 && versions[i].version > current) return false;
    }
    return true;
}

// FD_SET and friends call this to bounds-check; nonzero means fine.
int darwin_check_fd_set_overflow(int fd, const void*, int) { return fd >= 0 && fd < 1024; }

// Vouchers carry no state here: no previous voucher state to restore.
void* darwin_voucher_mach_msg_set(void*) { return nullptr; }

}  // namespace

// The unwinder entries (_Unwind_*, __register_frame) aren't here: the Linker
// takes them from the libunwind built into the Mach-O libc++.
void register_misc(loader::HostLibrary& library) {
    define(library, "_os_log_create", &darwin_os_log_create);
    define(library, "__os_log_default", &default_log);
    define(library, "__os_log_impl", &darwin_os_log_impl);
    define(library, "_os_log_type_enabled", &darwin_os_log_type_enabled);
    define(library, "_os_release", &darwin_os_release);
    define(library, "_os_retain", &darwin_os_retain);
    define(library, "__os_activity_current", &activity_current);
    define(library, "__os_activity_create", &darwin_os_activity_create);
    define(library, "_os_activity_scope_enter", &darwin_os_activity_scope_enter);
    define(library, "_os_activity_scope_leave", &darwin_os_activity_scope_leave);
    define(library, "_backtrace", &darwin_backtrace);
    define(library, "_backtrace_symbols", &darwin_backtrace_symbols);
    define(library, "_sys_icache_invalidate", &darwin_sys_icache_invalidate);
    define(library, "__res", &res_state);
    define(library, "__tlv_atexit", &darwin_tlv_atexit);
    define(library, "__availability_version_check", &darwin_availability_version_check);
    define(library, "___darwin_check_fd_set_overflow", &darwin_check_fd_set_overflow);
    define(library, "_voucher_mach_msg_set", &darwin_voucher_mach_msg_set);
}

}  // namespace nightcap::darwin
