// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Comparators may throw. glibc's qsort frames carry a personality routine
// libunwind can't run; these frames need no cleanup, so they carry none.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "registry.h"

namespace nightcap::darwin {
namespace {

using Compare = int (*)(const void*, const void*);

constexpr std::size_t kInsertionLimit = 16;

void swap_bytes(char* a, char* b, std::size_t size) {
    for (; size >= 8; size -= 8, a += 8, b += 8) {
        std::uint64_t x, y;
        std::memcpy(&x, a, 8);
        std::memcpy(&y, b, 8);
        std::memcpy(a, &y, 8);
        std::memcpy(b, &x, 8);
    }
    for (; size > 0; --size, ++a, ++b) {
        const char t = *a;
        *a = *b;
        *b = t;
    }
}

struct Array {
    char* base;
    std::size_t size;
    Compare compare;

    char* at(std::size_t i) const { return base + i * size; }
    bool less(std::size_t i, std::size_t j) const { return compare(at(i), at(j)) < 0; }
    void swap(std::size_t i, std::size_t j) const { swap_bytes(at(i), at(j), size); }
};

void insertion_sort(const Array& a, std::size_t n) {
    for (std::size_t i = 1; i < n; ++i) {
        for (std::size_t j = i; j > 0 && a.less(j, j - 1); --j) a.swap(j, j - 1);
    }
}

void sift_down(const Array& a, std::size_t root, std::size_t n) {
    for (std::size_t child; (child = 2 * root + 1) < n; root = child) {
        if (child + 1 < n && a.less(child, child + 1)) ++child;
        if (!a.less(root, child)) return;
        a.swap(root, child);
    }
}

void heap_sort(const Array& a, std::size_t n) {
    for (std::size_t i = n / 2; i-- > 0;) sift_down(a, i, n);
    for (std::size_t end = n; end-- > 1;) {
        a.swap(0, end);
        sift_down(a, 0, end);
    }
}

// Heapsort past 2 log2(n) levels; recursing only into the smaller side bounds the stack.
void intro_sort(Array a, std::size_t n, int depth) {
    while (n > kInsertionLimit) {
        if (depth-- == 0) return heap_sort(a, n);
        const std::size_t mid = n / 2, last = n - 1;
        if (a.less(mid, 0)) a.swap(mid, 0);
        if (a.less(last, 0)) a.swap(last, 0);
        if (a.less(last, mid)) a.swap(last, mid);
        a.swap(0, mid);  // pivot at 0; a[last] >= pivot stops the upward scan
        std::size_t i = 0, j = n;
        for (;;) {
            do ++i;
            while (a.less(i, 0));
            do --j;
            while (a.less(0, j));
            if (i >= j) break;
            a.swap(i, j);
        }
        a.swap(0, j);
        const std::size_t left = j, right = n - j - 1;
        Array upper{a.at(j + 1), a.size, a.compare};
        if (left < right) {
            intro_sort(a, left, depth);
            a = upper;
            n = right;
        } else {
            intro_sort(upper, right, depth);
            n = left;
        }
    }
    insertion_sort(a, n);
}

void darwin_qsort(void* base, std::size_t count, std::size_t size, Compare compare) {
    if (count < 2 || size == 0) return;
    intro_sort(Array{static_cast<char*>(base), size, compare}, count, 2 * std::bit_width(count));
}

void* darwin_bsearch(const void* key, const void* base, std::size_t count, std::size_t size, Compare compare) {
    const auto* first = static_cast<const char*>(base);
    while (count > 0) {
        const char* middle = first + (count / 2) * size;
        const int order = compare(key, middle);
        if (order == 0) return const_cast<char*>(middle);
        if (order > 0) {
            first = middle + size;
            count -= count / 2 + 1;
        } else {
            count /= 2;
        }
    }
    return nullptr;
}

}  // namespace

void register_sort(loader::HostLibrary& library) {
    define(library, "_qsort", &darwin_qsort);
    define(library, "_bsearch", &darwin_bsearch);
}

}  // namespace nightcap::darwin
