// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ak_qt.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "../libsystem/images.h"

namespace nightcap::darwin::ak {
namespace {

// Qt 5's own layouts and enum values.
struct QtPalette {
    alignas(8) std::byte bytes[16];
};
struct QtList {
    struct Data {
        int references, allocated, begin, end;
        void* items[1];
    };
    Data* data;
};
constexpr int kPolishedAttribute = 66;  // Qt::WA_WState_Polished
// QStyle's first virtuals after QObject's twelve.
constexpr int kPolish = 12;
constexpr int kUnpolish = 13;

struct Qt {
    void (*app_palette)(QtPalette*);
    void (*copy_palette)(QtPalette*, const QtPalette*);
    void (*assign_palette)(QtPalette*, const QtPalette*);
    void (*destroy_palette)(QtPalette*);
    bool (*same_palette)(const QtPalette*, const QtPalette*);
    void (*all_widgets)(QtList*);
    void (*dispose)(QtList::Data*);
    bool (*has_attribute)(const void*, int);
    void* (*style)(const void*);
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
    const bool found =
        find(qt.app_palette, "__ZN15QGuiApplication7paletteEv") && find(qt.copy_palette, "__ZN8QPaletteC1ERKS_") &&
        find(qt.assign_palette, "__ZN8QPaletteaSERKS_") && find(qt.destroy_palette, "__ZN8QPaletteD1Ev") &&
        find(qt.same_palette, "__ZNK8QPaletteeqERKS_") && find(qt.all_widgets, "__ZN12QApplication10allWidgetsEv") &&
        find(qt.dispose, "__ZN9QListData7disposeEPNS_4DataE") &&
        find(qt.has_attribute, "__ZNK7QWidget20testAttribute_helperEN2Qt15WidgetAttributeE") &&
        find(qt.style, "__ZNK7QWidget5styleEv");
    return found ? std::optional(qt) : std::nullopt;
}

void polish_again(const Qt& qt) {
    using Polish = void (*)(void* style, void* widget);
    QtList widgets{};
    qt.all_widgets(&widgets);
    QtList::Data& list = *widgets.data;
    for (void* widget : std::span(list.items + list.begin, static_cast<std::size_t>(list.end - list.begin))) {
        // Qt polishes the others itself when they first show.
        if (!qt.has_attribute(widget, kPolishedAttribute)) continue;
        void* style = qt.style(widget);
        const Polish* methods = *static_cast<const Polish**>(style);
        methods[kUnpolish](style, widget);
        methods[kPolish](style, widget);
    }
    // An empty list is Qt's shared one, which has no count.
    if (list.references == 1) qt.dispose(&list);
}

}  // namespace

void refresh_qt_widget_colors() {
    static std::optional<Qt> qt;
    static std::optional<QtPalette> last;
    if (!qt && !(qt = find_qt())) return;
    QtPalette now;
    qt->app_palette(&now);
    if (!last) {
        qt->copy_palette(&last.emplace(), &now);
    } else if (!qt->same_palette(&*last, &now)) {
        qt->assign_palette(&*last, &now);
        polish_again(*qt);
    }
    qt->destroy_palette(&now);
}

}  // namespace nightcap::darwin::ak
