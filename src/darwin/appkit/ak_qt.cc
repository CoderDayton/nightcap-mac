// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ak_qt.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../libsystem/images.h"
#include "nightcap/darwin/appkit.h"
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
constexpr int kTranslucentAttribute = 120;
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
bool is_a(void* object, const char* name) {
    using Metacast = void* (*)(void* object, const char* name);
    return (*static_cast<const Metacast**>(object))[kMetacast](object, name) != nullptr;
}
bool is_visible_engine_view(void* widget) {
    return (data_of(widget).low_attributes & kVisibleAttribute) != 0 && is_a(widget, "RBX::Studio::QEngineWidget");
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

// ---- Right-click menus.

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
constexpr std::uint16_t kMouseMoveEvent = 5;
constexpr std::uint16_t kPolishEvent = 75;
constexpr int kEventNotifyCallback = 0;

struct QtMenus {
    bool (*listen)(int callback, bool (*)(void**));
    void (*make_string)(QtString*, const char*, int);
    void (*free_string)(QtString::Data*, std::size_t, std::size_t);
    void (*set_attribute)(void*, int, bool);
    void (*style_sheet)(QtString*, const void*);
    void (*set_style_sheet)(void*, const QtString*);
    void* (*active_action)(const void* menu);
    void* (*submenu)(const void* action);
    void (*open_submenu)(void* menu);  // of the active action, if it has one that isn't open
    void* (*active_popup)();
};

// The File menu's look, which Roblox draws itself.
struct MenuColors {
    std::string_view background, border, text, disabled, selected, line;
    std::string_view tick;  // a picture of Studio's
};
constexpr MenuColors kDarkMenu{
    "#202227", "#2d3038", "#f7f7f8", "#7a7d86", "#353840", "#353840", "AnimationEditor/icon_checkmark.png"};
constexpr MenuColors kLightMenu{
    "#ffffff", "#d9dade", "#202227", "#9a9ca3", "#e9eaed", "#e3e4e8", "RoactStudioWidgets/icon_tick.png"};

std::string sheet_for(const MenuColors& colors) {
    const auto contents = std::filesystem::path(executable_path()).parent_path().parent_path();
    const auto tick = contents / "Resources/StudioContent/textures" / colors.tick;
    return std::format(R"(
QMenu {{ margin: 0px; padding: 4px 0px; border: 1px solid {1}; border-radius: 8px; background-color: {0}; }}
QMenu::item {{ margin: 0px 4px; padding: 4px 24px 4px 8px; min-width: 120px; min-height: 18px; border-radius: 4px;
              font-family: "Builder Sans"; font-size: 14px; color: {2}; background-color: transparent; }}
QMenu::item:selected {{ background-color: {4}; }}
QMenu::item:disabled {{ color: {3}; background-color: transparent; }}
QMenu::separator {{ height: 1px; margin: 3px 0px; background-color: {5}; }}
QMenu::indicator {{ width: 12px; height: 9px; margin-left: 8px; }}
QMenu::indicator:checked {{ image: url("{6}"); }}
)",
                       colors.background, colors.border, colors.text, colors.disabled, colors.selected, colors.line,
                       tick.string());
}

std::optional<QtMenus> g_menus;
QtString g_dark_menu{}, g_light_menu{};
bool g_dark = true;

std::optional<QtMenus> find_qt_menus() {
    QtMenus menus{};
    const bool found = find(menus.listen, "__ZN9QInternal16registerCallbackENS_8CallbackEPFbPPvE") &&
                       find(menus.make_string, "__ZN7QString15fromUtf8_helperEPKci") &&
                       find(menus.free_string, "__ZN10QArrayData10deallocateEPS_mm") &&
                       find(menus.set_attribute, "__ZN7QWidget12setAttributeEN2Qt15WidgetAttributeEb") &&
                       find(menus.style_sheet, "__ZNK7QWidget10styleSheetEv") &&
                       find(menus.set_style_sheet, "__ZN7QWidget13setStyleSheetERK7QString") &&
                       find(menus.active_action, "__ZNK5QMenu12activeActionEv") &&
                       find(menus.submenu, "__ZNK7QAction4menuEv") &&
                       find(menus.open_submenu, "__ZN5QMenu20internalDelayedPopupEv") &&
                       find(menus.active_popup, "__ZN12QApplication17activePopupWidgetEv");
    return found ? std::optional(menus) : std::nullopt;
}

enum class MenuSheet { kNone, kOurs, kStudios };
MenuSheet sheet_of(const void* menu) {
    QtString sheet{};
    g_menus->style_sheet(&sheet, menu);
    const bool ours = sheet.data == g_dark_menu.data || sheet.data == g_light_menu.data;
    const bool empty = sheet.data->size == 0;
    // Qt's shared empty string counts no references.
    std::atomic_ref references(sheet.data->references);
    if (references.load() > 0 && references.fetch_sub(1) == 1) g_menus->free_string(sheet.data, 2, 8);
    return ours ? MenuSheet::kOurs : empty ? MenuSheet::kNone : MenuSheet::kStudios;
}
const QtString& menu_sheet() { return g_dark ? g_dark_menu : g_light_menu; }

void style_menu(void* menu) {
    if (sheet_of(menu) != MenuSheet::kNone) return;
    g_menus->set_attribute(menu, kTranslucentAttribute, true);
    g_menus->set_style_sheet(menu, &menu_sheet());
}

void restyle_menus(const Qt& qt) {
    if (!g_menus) return;
    for (void* widget : all_widgets(qt)) {
        if (is_a(widget, "QMenu") && sheet_of(widget) == MenuSheet::kOurs)
            g_menus->set_style_sheet(widget, &menu_sheet());
    }
}

std::optional<Qt> g_qt;

// Qt opens a submenu 256 ms after the mouse reaches its row. This opens it once the mouse stays on the row from one
// check to the next.
constexpr std::chrono::milliseconds kRowCheck{40};
void* g_hovered_menu = nullptr;  // set while a check is due
void* g_hovered_row = nullptr;

bool is_visible(const void* widget) { return (data_of(widget).low_attributes & kVisibleAttribute) != 0; }
void* closed_submenu_row(const void* menu) {
    void* row = g_menus->active_action(menu);
    const void* submenu = row != nullptr ? g_menus->submenu(row) : nullptr;
    return submenu != nullptr && !is_visible(submenu) ? row : nullptr;
}
void check_hovered_row(void*) {
    void* menu = std::exchange(g_hovered_menu, nullptr);
    void* before = std::exchange(g_hovered_row, nullptr);
    if (!std::ranges::contains(all_widgets(*g_qt), menu) || !is_visible(menu)) return;
    void* row = closed_submenu_row(menu);
    if (row == nullptr) return;
    if (row == before) return g_menus->open_submenu(menu);
    g_hovered_menu = menu;
    g_hovered_row = row;
    queue_after_f(main_queue_object(), kRowCheck, nullptr, &check_hovered_row);
}
void mouse_moved_in(void* menu) {
    if (g_hovered_menu != nullptr) return;
    // With a submenu open, Qt's own wait lets the mouse cross other rows on its way into it.
    void* row = g_menus->active_action(menu);
    const void* submenu = row != nullptr ? g_menus->submenu(row) : nullptr;
    if (submenu != nullptr && is_visible(submenu)) return;
    g_hovered_menu = menu;
    queue_after_f(main_queue_object(), kRowCheck, nullptr, &check_hovered_row);
}

// Runs before every Qt event, on any thread. Qt polishes a menu once, just before it first measures it.
bool before_qt_event(void** event) {
    void* object = event[0];
    const std::uint16_t type = static_cast<const QtEvent*>(event[1])->type;
    if ((type != kPolishEvent && type != kMouseMoveEvent) || !is_a(object, "QMenu")) return false;
    type == kPolishEvent ? style_menu(object) : mouse_moved_in(object);
    return false;
}

constexpr const char* kShortcutText = "__ZNK12QKeySequence8toStringENS_14SequenceFormatE";
// Qt's native format on a Mac is the symbols on a Mac keyboard. The portable one is the words of other keyboards.
void* shortcut_in_words(void* text, const void* shortcut, int) {
    constexpr int kPortableText = 1;
    using ToString = void* (*)(void* text, const void* shortcut, int format);
    static const ToString to_string = [] {
        ToString function = nullptr;
        find(function, kShortcutText);
        return function;
    }();
    return to_string(text, shortcut, kPortableText);
}

bool g_asked = false;
// Long enough for the engine to take the new color, or the new size, and draw.
constexpr std::chrono::milliseconds kEngineDraws{150};

}  // namespace

void style_qt_menus() {
    if (g_menus || (!g_qt && !(g_qt = find_qt())) || !(g_menus = find_qt_menus())) return;
    const std::string dark = sheet_for(kDarkMenu), light = sheet_for(kLightMenu);
    g_menus->make_string(&g_dark_menu, dark.data(), static_cast<int>(dark.size()));
    g_menus->make_string(&g_light_menu, light.data(), static_cast<int>(light.size()));
    g_menus->listen(kEventNotifyCallback, &before_qt_event);
}

bool qt_menu_is_open() {
    void* popup = g_menus ? g_menus->active_popup() : nullptr;
    return popup != nullptr && is_a(popup, "QMenu");
}

void open_qt_context_menu() {
    struct QtPoint {
        int x, y;
    };
    void* (*focus_window)() = nullptr;
    void (*open)(void* window, bool by_mouse, const QtPoint* at, const QtPoint* on_screen, int modifiers) = nullptr;
    if (!find(focus_window, "__ZN15QGuiApplication11focusWindowEv") ||
        !find(open,
              "__ZN22QWindowSystemInterface22handleContextMenuEventEP7QWindowbRK6QPointS4_"
              "6QFlagsIN2Qt16KeyboardModifierEE"))
        return;
    // Qt places a menu asked for by key at the widget's caret or selected row.
    const QtPoint unused{};
    if (void* window = focus_window(); window != nullptr) open(window, false, &unused, &unused, 0);
}

void set_qt_theme_color(std::uint32_t rgb) {
    const std::uint32_t red = rgb >> 16 & 0xff, green = rgb >> 8 & 0xff, blue = rgb & 0xff;
    g_dark = red * 299 + green * 587 + blue * 114 < 128'000;
}

void refresh_qt_widget_colors() {
    if (g_asked || (!g_qt && !(g_qt = find_qt()))) return;
    g_asked = true;
    queue_async_f(main_queue_object(), nullptr, [](void*) {
        g_asked = false;
        polish_again(*g_qt);
        restyle_menus(*g_qt);
        queue_after_f(main_queue_object(), kEngineDraws, nullptr, [](void*) {
            narrow_engine_views(*g_qt);
            queue_after_f(main_queue_object(), kEngineDraws, nullptr, [](void*) { widen_engine_views(*g_qt); });
        });
    });
}

}  // namespace nightcap::darwin::ak

namespace nightcap::darwin::appkit {

std::map<std::string, std::uintptr_t, std::less<>> studio_replacements() {
    return {{ak::kShortcutText, reinterpret_cast<std::uintptr_t>(&ak::shortcut_in_words)}};
}

}  // namespace nightcap::darwin::appkit
