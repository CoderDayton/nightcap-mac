// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

#include "../libsystem/images.h"

// Reaches the Qt 5 the client loads, by the names its libraries export and the layout of its objects.
namespace nightcap::darwin::ak {

// What QWidget's `data` points to.
struct QtWidgetData {
    std::uint64_t window;
    std::uint32_t low_attributes, flags, states;
    int left, top, right, bottom;
};
constexpr std::size_t kWidgetData = 0x28;
constexpr std::uint32_t kVisibleAttribute = 1U << 15;
constexpr int kMetacast = 1;
constexpr int kEventNotifyCallback = 0;

struct QtString {
    struct Data {
        int references, size;
    };
    Data* data;
};
struct QtEvent {
    void* methods;
    void* unused;
    std::uint16_t type;
};

template <typename F>
bool find(F& function, const char* name) {
    bool known = false;
    const auto address = find_loaded_symbol(name, &known);
    if (address) function = reinterpret_cast<F>(*address);
    return address.has_value();
}

inline const QtWidgetData& data_of(const void* widget) {
    return **reinterpret_cast<const QtWidgetData* const*>(static_cast<const std::byte*>(widget) + kWidgetData);
}
inline bool is_a(void* object, const char* name) {
    using Metacast = void* (*)(void* object, const char* name);
    return (*static_cast<const Metacast**>(object))[kMetacast](object, name) != nullptr;
}
inline bool is_visible(const void* widget) { return (data_of(widget).low_attributes & kVisibleAttribute) != 0; }

}  // namespace nightcap::darwin::ak
