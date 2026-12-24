// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ak_qt.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "../libsystem/images.h"
#include "nightcap/darwin/dispatch.h"

namespace nightcap::darwin::ak {
namespace {

struct QtList {
    struct Data {
        int references, allocated, begin, end;
        void* items[1];
    };
    Data* data;
};
struct QtSize {
    int width, height;
    bool operator==(const QtSize&) const = default;
};
// What QWidget's `data` points to.
struct QtWidgetData {
    std::uint64_t window;
    std::uint32_t low_attributes, flags, states;
    int left, top, right, bottom;
};
constexpr std::size_t kWidgetData = 0x28;
constexpr std::uint32_t kVisibleAttribute = 1U << 15;
constexpr int kPolishedAttribute = 66;
constexpr int kMetacast = 1;
// QStyle's first virtuals after QObject's twelve.
constexpr int kPolish = 12;
constexpr int kUnpolish = 13;

struct Qt {
    void (*all_widgets)(QtList*);
    void (*dispose)(QtList::Data*);
    bool (*has_high_attribute)(const void*, int);  // from 32 up
    void* (*style)(const void*);
    void (*resize)(void*, const QtSize*);
};

template <typename F>
bool find(F& function, const char* name) {
    bool known = false;
    const auto address = find_loaded_symbol(name, &known);
    if (address) function = reinterpret_cast<F>(*address);
    return address.has_value();
}

std::optional<Qt> find_qt() {
    Qt qt{};
    const bool found = find(qt.all_widgets, "__ZN12QApplication10allWidgetsEv") &&
                       find(qt.dispose, "__ZN9QListData7disposeEPNS_4DataE") &&
                       find(qt.has_high_attribute, "__ZNK7QWidget20testAttribute_helperEN2Qt15WidgetAttributeE") &&
                       find(qt.style, "__ZNK7QWidget5styleEv") && find(qt.resize, "__ZN7QWidget6resizeERK5QSize");
    return found ? std::optional(qt) : std::nullopt;
}

std::vector<void*> all_widgets(const Qt& qt) {
    QtList widgets{};
    qt.all_widgets(&widgets);
    QtList::Data& list = *widgets.data;
    const std::span items(list.items + list.begin, static_cast<std::size_t>(list.end - list.begin));
    std::vector<void*> all(items.begin(), items.end());
    // An empty list is Qt's shared one, which has no count.
    if (list.references == 1) qt.dispose(&list);
    return all;
}

void polish_again(const Qt& qt) {
    using Polish = void (*)(void* style, void* widget);
    for (void* widget : all_widgets(qt)) {
        // Qt polishes the others itself when they first show.
        if (!qt.has_high_attribute(widget, kPolishedAttribute)) continue;
        void* style = qt.style(widget);
        const Polish* methods = *static_cast<const Polish**>(style);
        methods[kUnpolish](style, widget);
        methods[kPolish](style, widget);
    }
}

const QtWidgetData& data_of(const void* widget) {
    return **reinterpret_cast<const QtWidgetData* const*>(static_cast<const std::byte*>(widget) + kWidgetData);
}
QtSize size_of(const void* widget) {
    const QtWidgetData& data = data_of(widget);
    return {data.right - data.left + 1, data.bottom - data.top + 1};
}
bool is_visible_engine_view(void* widget) {
    using Metacast = void* (*)(void* object, const char* name);
    return (data_of(widget).low_attributes & kVisibleAttribute) != 0 &&
           (*static_cast<const Metacast**>(widget))[kMetacast](widget, "RBX::Studio::QEngineWidget") != nullptr;
}

struct Narrowed {
    void* widget;
    QtSize size;
};
std::vector<Narrowed> g_narrowed;

void widen_engine_views(const Qt& qt) {
    const std::vector<void*> alive = all_widgets(qt);
    for (const auto& [widget, size] : std::exchange(g_narrowed, {})) {
        // A layout may have sized it since.
        if (!std::ranges::contains(alive, widget) || size_of(widget) != QtSize{size.width - 1, size.height}) continue;
        qt.resize(widget, &size);
    }
}
// The engine draws a still view again only at a new size.
void narrow_engine_views(const Qt& qt) {
    widen_engine_views(qt);
    for (void* widget : all_widgets(qt)) {
        if (!is_visible_engine_view(widget)) continue;
        const QtSize size = size_of(widget);
        if (size.width < 2) continue;
        g_narrowed.push_back({widget, size});
        const QtSize narrower{size.width - 1, size.height};
        qt.resize(widget, &narrower);
    }
}

std::optional<Qt> g_qt;
bool g_asked = false;
// Long enough for the engine to take the new color, or the new size, and draw.
constexpr std::chrono::milliseconds kEngineDraws{150};

}  // namespace

void refresh_qt_widget_colors() {
    if (g_asked || (!g_qt && !(g_qt = find_qt()))) return;
    g_asked = true;
    queue_async_f(main_queue_object(), nullptr, [](void*) {
        g_asked = false;
        polish_again(*g_qt);
        queue_after_f(main_queue_object(), kEngineDraws, nullptr, [](void*) {
            narrow_engine_views(*g_qt);
            queue_after_f(main_queue_object(), kEngineDraws, nullptr, [](void*) { widen_engine_views(*g_qt); });
        });
    });
}

}  // namespace nightcap::darwin::ak
