// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdlib>
#include <cstring>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

extern "C" void _Unwind_Resume(void*);
extern "C" void __register_frame(void*);

namespace {

int destroyed = 0;

struct Counted {
    ~Counted() { ++destroyed; }
};

[[gnu::noinline]] void thrower(int depth) {
    Counted counted;
    if (depth == 0) throw std::runtime_error("from depth 0");
    thrower(depth - 1);
    asm volatile("");  // no tail call: each level keeps a frame to clean up
}

void copy_out(const std::string& text, char* out, std::size_t size) {
    std::strncpy(out, text.c_str(), size - 1);
    out[size - 1] = '\0';
}

}  // namespace

extern "C" int probe_throw(int depth, char* what, std::size_t size) {
    destroyed = 0;
    try {
        thrower(depth);
    } catch (const std::exception& e) {
        copy_out(e.what(), what, size);
        return destroyed;
    }
    return -1;
}

// The throw crosses libSystem's qsort, a host frame.
extern "C" int probe_qsort_throw() {
    int values[] = {3, 1, 2};
    try {
        std::qsort(values, 3, sizeof(int),
                   [](const void*, const void*) -> int { throw std::runtime_error("compare"); });
    } catch (const std::runtime_error&) {
        return 1;
    }
    return 0;
}

namespace {
int compare_ints(const void* a, const void* b) {
    const int x = *static_cast<const int*>(a), y = *static_cast<const int*>(b);
    return (x > y) - (x < y);
}
}  // namespace

extern "C" void probe_qsort(int* values, std::size_t count) { std::qsort(values, count, sizeof(int), compare_ints); }

extern "C" const int* probe_bsearch(int key, const int* values, std::size_t count) {
    return static_cast<const int*>(std::bsearch(&key, values, count, sizeof(int), compare_ints));
}

extern "C" int probe_bsearch_throw() {
    const int values[] = {1, 2, 3};
    const int key = 2;
    try {
        std::bsearch(&key, values, 3, sizeof(int),
                     [](const void*, const void*) -> int { throw std::runtime_error("search"); });
    } catch (const std::runtime_error&) {
        return 1;
    }
    return 0;
}

// std::stol reads ERANGE from errno after wcstol.
extern "C" int probe_wide_overflow() {
    try {
        (void)std::stol(std::wstring(L"99999999999999999999"));
    } catch (const std::out_of_range&) {
        return 1;
    }
    return 0;
}

extern "C" int probe_catch_all() {
    try {
        throw 42;
    } catch (...) {
        return 1;
    }
}

extern "C" void probe_format(char* out, std::size_t size) {
    std::ostringstream stream;
    stream << 42 << ' ' << 2.5 << ' ' << std::hex << 255;
    copy_out(stream.str(), out, size);
}

extern "C" int probe_wide_class(const char* name, wchar_t c) {
    try {
        const std::locale locale(name);
        const auto& ctype = std::use_facet<std::ctype<wchar_t>>(locale);
        return (ctype.is(std::ctype_base::alpha, c) ? 1 : 0) | (ctype.is(std::ctype_base::upper, c) ? 2 : 0) |
               (ctype.toupper(c) != c ? 4 : 0);
    } catch (const std::runtime_error&) {
        return -1;
    }
}

extern "C" int probe_thread(int value) {
    int seen = 0;
    std::thread([&] { seen = value * 2; }).join();
    return seen;
}

extern "C" void* probe_unwind_resume() { return reinterpret_cast<void*>(&_Unwind_Resume); }
extern "C" void* probe_register_frame() { return reinterpret_cast<void*>(&__register_frame); }

int main() { return 0; }
