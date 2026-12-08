// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Built only with NIGHTCAP_EXPORT_STRESS: define() records every exported C function with a caller that makes its
// arguments from their types, so tests/darwin/export_stress can call each one with edge-case values.

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace nightcap::darwin::stress {

enum class Args {
    // Every pointer null, every number 0: what Darwin accepts with a zero length.
    kZero,
    // Pointers to zeroed buffers (empty strings, zeroed out-structs), numbers 16, objects and callbacks still null.
    kSmall,
};

struct Export {
    std::string name;
    std::size_t arity;
    // How many arguments are size_t: with kZero, a null pointer then comes with a zero length, which Darwin accepts.
    std::size_t sizes;
    bool variadic;
    void (*call)(const void* function, Args args);
    const void* function;
};

inline std::vector<Export>& exports() {
    static std::vector<Export> all;
    return all;
}

constexpr std::size_t kBuffers = 8;
constexpr std::size_t kBufferBytes = 64 * 1024;

inline unsigned char* buffer(std::size_t index) {
    alignas(64) static unsigned char buffers[kBuffers][kBufferBytes];
    unsigned char* out = buffers[index % kBuffers];
    std::memset(out, 0, kBufferBytes);
    return out;
}

template <typename T>
T make(Args args, std::size_t index) {
    if constexpr (std::is_pointer_v<T>) {
        using Pointee = std::remove_cv_t<std::remove_pointer_t<T>>;
        // A zeroed buffer is no valid object or callback on Darwin either.
        if constexpr (std::is_function_v<Pointee> ||
                      (std::is_class_v<Pointee> && !std::is_trivially_copyable_v<Pointee>)) {
            return nullptr;
        } else {
            if (args == Args::kZero) return nullptr;
            return reinterpret_cast<T>(buffer(index));
        }
    } else if constexpr (std::is_same_v<T, bool>) {
        return args == Args::kSmall;
    } else if constexpr (std::is_integral_v<T>) {
        return args == Args::kZero ? T{0} : T{16};
    } else if constexpr (std::is_floating_point_v<T>) {
        return args == Args::kZero ? T{0} : T{1};
    } else {
        return T{};
    }
}

// A va_list can't be made from nothing; Darwin crashes on a null one too.
template <typename T>
concept Makeable = !std::is_same_v<T, std::decay_t<std::va_list>> &&
                   (std::is_pointer_v<T> || std::is_arithmetic_v<T> || std::is_enum_v<T> ||
                    (std::is_default_constructible_v<T> && std::is_trivially_copyable_v<T>));

template <typename F>
struct Signature;
template <typename R, typename... A>
struct Signature<R(A...)> {
    static constexpr bool variadic = false;
    using Pointer = R (*)(A...);
};
template <typename R, typename... A>
struct Signature<R(A..., ...)> {
    static constexpr bool variadic = true;
    using Pointer = R (*)(A..., ...);
};
template <typename R, typename... A>
struct Signature<R(A...) noexcept> : Signature<R(A...)> {};
template <typename R, typename... A>
struct Signature<R(A..., ...) noexcept> : Signature<R(A..., ...)> {};

template <typename R, typename... A, std::size_t... I>
void invoke(R (*function)(A...), [[maybe_unused]] Args args, std::index_sequence<I...>) {
    (void)function(make<A>(args, I)...);
}

template <typename R, typename... A, std::size_t... I>
void invoke(R (*function)(A..., ...), [[maybe_unused]] Args args, std::index_sequence<I...>) {
    (void)function(make<A>(args, I)...);
}

template <typename R, typename... A>
void note_typed(std::string_view name, R (*function)(A...)) {
    if constexpr ((Makeable<A> && ...)) {
        exports().push_back(
            {std::string(name), sizeof...(A), (std::size_t{std::is_same_v<A, std::size_t>} + ... + 0), false,
             [](const void* raw, Args args) {
                 invoke(reinterpret_cast<R (*)(A...)>(const_cast<void*>(raw)), args, std::index_sequence_for<A...>{});
             },
             reinterpret_cast<const void*>(function)});
    }
}

template <typename R, typename... A>
void note_typed(std::string_view name, R (*function)(A..., ...)) {
    if constexpr ((Makeable<A> && ...)) {
        exports().push_back(
            {std::string(name), sizeof...(A), (std::size_t{std::is_same_v<A, std::size_t>} + ... + 0), true,
             [](const void* raw, Args args) {
                 invoke(reinterpret_cast<R (*)(A..., ...)>(const_cast<void*>(raw)), args,
                        std::index_sequence_for<A...>{});
             },
             reinterpret_cast<const void*>(function)});
    }
}

template <typename T>
void note(std::string_view name, T* address) {
    if constexpr (std::is_function_v<T>) {
        using Plain = typename Signature<T>::Pointer;
        note_typed(name, reinterpret_cast<Plain>(address));
    }
}

}  // namespace nightcap::darwin::stress
