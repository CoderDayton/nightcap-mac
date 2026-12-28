// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// <stdlib.h>, process exit, malloc basics and the compiler's runtime checks
// (__stack_chk_*, __assert_rtn).

#include <malloc.h>
#include <sys/random.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

#include "errno.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

extern "C" int __cxa_atexit(void (*)(void*), void*, void*);

namespace nightcap::darwin {
namespace {

std::uintptr_t initial_stack_guard() {
    std::uintptr_t value = 0;
    if (getrandom(&value, sizeof value, 0) != static_cast<ssize_t>(sizeof value) || value == 0) {
        value = reinterpret_cast<std::uintptr_t>(&value) ^ 0x5a17c0de5a17c0deu;
    }
    return value;
}

std::uintptr_t stack_chk_guard = initial_stack_guard();

[[noreturn]] void stack_chk_fail() {
    std::fputs("nightcap: stack buffer overflow detected\n", stderr);
    std::abort();
}

[[noreturn]] void assert_rtn(const char* function, const char* file, int line, const char* expression) {
    if (function != nullptr) {
        std::fprintf(stderr, "Assertion failed: (%s), function %s, file %s, line %d.\n", expression, function, file,
                     line);
    } else {
        std::fprintf(stderr, "Assertion failed: (%s), file %s, line %d.\n", expression, file, line);
    }
    std::abort();
}

// Returns its error instead of setting errno, so the number needs mapping.
int posix_memalign(void** out, std::size_t alignment, std::size_t size) {
    return to_darwin_errno(::posix_memalign(out, alignment, size));
}

// Darwin's realloc(p, 0) returns a new minimum-size block; glibc's frees p
// and returns NULL, which Darwin callers read as failure with p still live.
void* realloc(void* pointer, std::size_t size) { return ErrnoCall<&::realloc>::call(pointer, size == 0 ? 1 : size); }

void* reallocf(void* pointer, std::size_t size) {
    void* moved = realloc(pointer, size);
    if (moved == nullptr) std::free(pointer);
    return moved;
}

std::size_t malloc_size(const void* pointer) {
    return pointer == nullptr ? 0 : malloc_usable_size(const_cast<void*>(pointer));
}

std::size_t malloc_good_size(std::size_t size) { return size <= 16 ? 16 : (size + 15) & ~std::size_t{15}; }

char*** ns_get_environ() { return &environ; }

int g_argument_count = 0;
char** g_arguments = nullptr;
int* ns_get_argc() { return &g_argument_count; }
char*** ns_get_argv() { return &g_arguments; }

std::string g_temporary_directory;
std::string g_home_directory;

// The desktop sets these for Linux's Qt. Studio's Qt takes a theme name it doesn't know as a plain theme, without the
// system's file windows. Its scale would come on top of the one the windows already have.
bool is_desktop_qt_setting(std::string_view name) {
    return name.starts_with("QT_QPA_") || name == "QT_STYLE_OVERRIDE" || name == "QT_PLUGIN_PATH" ||
           name == "QT_SCALE_FACTOR" || name == "QT_SCREEN_SCALE_FACTORS";
}

char* client_getenv(const char* name) {
    if (is_desktop_qt_setting(name)) return nullptr;
    if (!g_temporary_directory.empty() && std::strcmp(name, "TMPDIR") == 0) return g_temporary_directory.data();
    if (!g_home_directory.empty() && std::strcmp(name, "HOME") == 0) return g_home_directory.data();
    return std::getenv(name);
}

ExitObserver g_exit_observer = nullptr;

void observe_exit(int status) {
    if (g_exit_observer != nullptr) g_exit_observer(status);
}

[[noreturn]] void client_exit(int status) {
    observe_exit(status);
    std::exit(status);
}

[[noreturn]] void client_quick_exit(int status) {
    observe_exit(status);
    ::_exit(status);
}

}  // namespace

void set_program_arguments(int count, char** arguments) { g_argument_count = count, g_arguments = arguments; }

void set_exit_observer(ExitObserver observer) { g_exit_observer = observer; }

void set_temporary_directory(const std::filesystem::path& directory) {
    g_temporary_directory = directory.empty() ? std::string() : (directory / "").string();
}
const std::string& temporary_directory() { return g_temporary_directory; }

void set_home_directory(const std::filesystem::path& home) { g_home_directory = home.string(); }
const char* home_directory() { return g_home_directory.empty() ? std::getenv("HOME") : g_home_directory.c_str(); }

void register_stdlib(loader::HostLibrary& library) {
    define(library, "_realloc", &realloc);
    define(library, "_reallocf", &reallocf);
    define(library, "_vfree", &::free);
    define(library, "_posix_memalign", &posix_memalign);
    define(library, "_malloc_size", &malloc_size);
    define(library, "_malloc_good_size", &malloc_good_size);

    define(library, "_div", &::div);
    define(library, "_ldiv", &::ldiv);
    define(library, "_lldiv", &::lldiv);

    define(library, "_environ", &environ);
    define(library, "__NSGetEnviron", &ns_get_environ);
    define(library, "__NSGetArgc", &ns_get_argc);
    define(library, "__NSGetArgv", &ns_get_argv);
    define(library, "_getenv", &client_getenv);

    define(library, "___cxa_atexit", &::__cxa_atexit);
    define(library, "_exit", &client_exit);
    define(library, "__exit", &client_quick_exit);
    define(library, "__Exit", &client_quick_exit);

    define(library, "___stack_chk_guard", &stack_chk_guard);
    define(library, "___stack_chk_fail", &stack_chk_fail);
    define(library, "___assert_rtn", &assert_rtn);
}

}  // namespace nightcap::darwin
