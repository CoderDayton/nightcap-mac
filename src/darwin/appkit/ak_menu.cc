// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Menus, cells and the smaller AppKit classes Qt's Cocoa plugin and style use.
// Menus keep a real item tree, since Qt builds and walks them; only scroll bars are drawn.
// Everything rests on the lenient base, so a selector not listed here logs and
// returns nil. Methods that return a double are listed explicitly, because the
// fallback answers as if every unknown method returned an integer.

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <numbers>
#include <string>

#include "ak.h"
#include "ak_print.h"
#include "graphics/cg.h"
#include "nightcap/darwin/coregraphics.h"

namespace nightcap::darwin::ak {

namespace {

constexpr std::int64_t kNotFound = -1;

// Weak links (item -> menu, menu -> supermenu) keep the raw pointer bits in a
// slot's numbers, which the state never releases.
Id weak_prop(Id self, const char* key) {
    Id value = nullptr;
    std::memcpy(&value, &slot(self, key).v[0], sizeof value);
    return value;
}
void set_weak_prop(Id self, const char* key, Id value) { std::memcpy(&slot(self, key).v[0], &value, sizeof value); }

void noop(Id, Sel) {}

// controlView doesn't retain its view (the view owns the cell).
Id cell_control_view(Id self, Sel) { return weak_prop(self, "controlView"); }
void cell_set_control_view(Id self, Sel, Id view) { set_weak_prop(self, "controlView", view); }
// Cells draw nothing here; the window's content comes from the client's own rendering.
void cell_draw_in_view(Id, Sel, Rect, Id) {}
signed char no(Id, Sel) { return 0; }

Class value_class(const char* name, Class super, std::initializer_list<Prop> props) {
    Builder b(name, super);
    if (super == &objc::g_nsobject_class) {
        b.ivar("_impl").method("dealloc", ak_dealloc);
        add_fallback(b);
    }
    define_props(b, props);
    return b.finish();
}

Id singleton_of(Class cls) {
    static std::recursive_mutex lock;
    const std::lock_guard hold(lock);
    static std::map<Class, Id> made;
    Id& one = made[cls];
    if (one == nullptr) one = msg(cmsg(cls, "alloc"), "init");
    return one;
}
Id shared(Class cls, Sel) { return singleton_of(cls); }

// NSMenu.
Id items_of(Id menu) {
    Id items = object_prop(menu, "itemArray");
    if (items == nullptr) {
        items = msg(cmsg(objc::class_named("NSMutableArray"), "alloc"), "init");
        set_object_prop(menu, "itemArray", items);
        objc::release(items);
    }
    return items;
}
std::int64_t menu_count(Id self, Sel) { return msg<std::int64_t>(items_of(self), "count"); }
Id menu_init(Id self, Sel) {
    set_number_prop(self, "autoenablesItems", 1);
    return self;
}
Id menu_init_title(Id self, Sel, Id title) {
    menu_init(self, nullptr);
    set_object_prop(self, "title", title);
    return self;
}
// A snapshot, as on macOS, so callers can change the menu while walking it.
Id menu_items(Id self, Sel) { return cmsg(objc::class_named("NSArray"), "arrayWithArray:", items_of(self)); }
void menu_set_items(Id self, Sel, Id items) {
    msg<void>(self, "removeAllItems");
    const auto count = items != nullptr ? msg<std::int64_t>(items, "count") : 0;
    for (std::int64_t i = 0; i < count; ++i) msg<void>(self, "addItem:", msg(items, "objectAtIndex:", i));
}
Id menu_item_at(Id self, Sel, std::int64_t index) {
    return index >= 0 && index < menu_count(self, nullptr) ? msg(items_of(self), "objectAtIndex:", index) : nullptr;
}
std::int64_t menu_index_of(Id self, Sel, Id item) {
    for (std::int64_t i = 0, n = menu_count(self, nullptr); i < n; ++i) {
        if (msg(items_of(self), "objectAtIndex:", i) == item) return i;
    }
    return kNotFound;
}
void menu_remove(Id self, Sel, Id item);
void menu_insert(Id self, Sel, Id item, std::int64_t index) {
    if (item == nullptr) return;
    // An item lives in one menu: take it out of its old one first.
    objc::retain(item);
    if (Id owner = weak_prop(item, "menu")) menu_remove(owner, nullptr, item);
    const std::int64_t count = menu_count(self, nullptr);
    msg<void>(items_of(self), "insertObject:atIndex:", item, index < 0 || index > count ? count : index);
    set_weak_prop(item, "menu", self);
    if (Id sub = object_prop(item, "submenu")) set_weak_prop(sub, "supermenu", self);
    objc::release(item);
}
void menu_add(Id self, Sel, Id item) { menu_insert(self, nullptr, item, menu_count(self, nullptr)); }
void menu_remove_at(Id self, Sel, std::int64_t index) {
    Id item = menu_item_at(self, nullptr, index);
    if (item == nullptr) return;
    set_weak_prop(item, "menu", nullptr);
    if (Id sub = object_prop(item, "submenu")) set_weak_prop(sub, "supermenu", nullptr);
    msg<void>(items_of(self), "removeObjectAtIndex:", index);
}
void menu_remove(Id self, Sel, Id item) { menu_remove_at(self, nullptr, menu_index_of(self, nullptr, item)); }
void menu_remove_all(Id self, Sel) {
    while (menu_count(self, nullptr) > 0) menu_remove_at(self, nullptr, menu_count(self, nullptr) - 1);
}
Id menu_insert_titled(Id self, Sel, Id title, Sel action, Id key, std::int64_t index) {
    Id item =
        msg(cmsg(objc::class_named("NSMenuItem"), "alloc"), "initWithTitle:action:keyEquivalent:", title, action, key);
    menu_insert(self, nullptr, item, index);
    objc::release(item);
    return item;
}
Id menu_add_titled(Id self, Sel, Id title, Sel action, Id key) {
    return menu_insert_titled(self, nullptr, title, action, key, menu_count(self, nullptr));
}
std::int64_t menu_index_with_tag(Id self, Sel, std::int64_t tag) {
    for (std::int64_t i = 0, n = menu_count(self, nullptr); i < n; ++i) {
        if (msg<std::int64_t>(menu_item_at(self, nullptr, i), "tag") == tag) return i;
    }
    return kNotFound;
}
Id menu_item_with_tag(Id self, Sel, std::int64_t tag) {
    return menu_item_at(self, nullptr, menu_index_with_tag(self, nullptr, tag));
}
std::int64_t menu_index_with_title(Id self, Sel, Id title) {
    for (std::int64_t i = 0, n = menu_count(self, nullptr); i < n; ++i) {
        Id own = msg(menu_item_at(self, nullptr, i), "title");
        if (own != nullptr && title != nullptr && msg<bool>(own, "isEqualToString:", title)) return i;
    }
    return kNotFound;
}
Id menu_item_with_title(Id self, Sel, Id title) {
    return menu_item_at(self, nullptr, menu_index_with_title(self, nullptr, title));
}
std::int64_t menu_index_with_submenu(Id self, Sel, Id submenu) {
    for (std::int64_t i = 0, n = menu_count(self, nullptr); i < n; ++i) {
        if (object_prop(menu_item_at(self, nullptr, i), "submenu") == submenu) return i;
    }
    return kNotFound;
}
void menu_set_submenu_for(Id, Sel, Id submenu, Id item) {
    if (item != nullptr) msg<void>(item, "setSubmenu:", submenu);
}
Id menu_supermenu(Id self, Sel) { return weak_prop(self, "supermenu"); }
void menu_set_supermenu(Id self, Sel, Id menu) { set_weak_prop(self, "supermenu", menu); }
// Menus are never shown, so a pop-up returns at once as if dismissed.
signed char menu_pop_up(Id, Sel, Id, Point, Id) { return 0; }
void menu_dealloc(Id self, Sel sel) {
    if (Id items = object_prop(self, "itemArray")) {
        for (std::int64_t i = 0, n = msg<std::int64_t>(items, "count"); i < n; ++i) {
            Id item = msg(items, "objectAtIndex:", i);
            if (weak_prop(item, "menu") == self) set_weak_prop(item, "menu", nullptr);
            Id sub = object_prop(item, "submenu");
            if (sub != nullptr && weak_prop(sub, "supermenu") == self) set_weak_prop(sub, "supermenu", nullptr);
        }
    }
    ak_dealloc(self, sel);
}

// NSMenuItem.
Id item_init_title(Id self, Sel, Id title, Sel action, Id key) {
    set_number_prop(self, "enabled", 1);
    set_object_prop(self, "title", title != nullptr ? title : string_utf8(""));
    set_number_prop(self, "action", static_cast<double>(reinterpret_cast<std::uintptr_t>(action)));
    set_object_prop(self, "keyEquivalent", key != nullptr ? key : string_utf8(""));
    return self;
}
Id item_init(Id self, Sel) { return item_init_title(self, nullptr, nullptr, nullptr, nullptr); }
Id item_separator(Class cls, Sel) {
    Id item = msg(cmsg(cls, "alloc"), "init");
    set_number_prop(item, "separatorItem", 1);
    set_number_prop(item, "enabled", 0);
    return keep(item);
}
Id item_menu(Id self, Sel) { return weak_prop(self, "menu"); }
void item_set_menu(Id self, Sel, Id menu) {
    set_weak_prop(self, "menu", menu);
    if (Id sub = object_prop(self, "submenu")) set_weak_prop(sub, "supermenu", menu);
}
Id item_submenu(Id self, Sel) { return object_prop(self, "submenu"); }
void item_set_submenu(Id self, Sel, Id submenu) {
    if (Id old = object_prop(self, "submenu")) set_weak_prop(old, "supermenu", nullptr);
    set_object_prop(self, "submenu", submenu);
    if (submenu != nullptr) set_weak_prop(submenu, "supermenu", weak_prop(self, "menu"));
}
signed char item_has_submenu(Id self, Sel) { return object_prop(self, "submenu") != nullptr; }
Id item_parent(Id self, Sel) {
    Id menu = weak_prop(self, "menu");
    Id super = menu != nullptr ? weak_prop(menu, "supermenu") : nullptr;
    return super != nullptr ? menu_item_at(super, nullptr, menu_index_with_submenu(super, nullptr, menu)) : nullptr;
}
void item_dealloc(Id self, Sel sel) {
    if (Id sub = object_prop(self, "submenu")) set_weak_prop(sub, "supermenu", nullptr);
    ak_dealloc(self, sel);
}

// Cells and controls.
Id cell_init_text(Id self, Sel, Id text) {
    set_number_prop(self, "enabled", 1);
    set_object_prop(self, "title", text);
    return self;
}
Id cell_init_image(Id self, Sel, Id image) {
    set_number_prop(self, "enabled", 1);
    set_object_prop(self, "image", image);
    return self;
}
Id popup_cell_init(Id self, Sel, Id text, signed char pulls_down) {
    cell_init_text(self, nullptr, text);
    set_number_prop(self, "pullsDown", pulls_down);
    return self;
}
Id popup_init(Id self, Sel, Rect frame, signed char pulls_down) {
    static const Imp view_init = objc::find_imp(objc::class_named("NSView"), objc::sel_register("initWithFrame:"));
    self = reinterpret_cast<Id (*)(Id, Sel, Rect)>(view_init)(self, objc::sel_register("initWithFrame:"), frame);
    if (self == nullptr) return nullptr;
    set_number_prop(self, "pullsDown", pulls_down);
    set_number_prop(self, "enabled", 1);
    return self;
}
Id popup_menu(Id self, Sel) {
    Id menu = object_prop(self, "menu");
    if (menu == nullptr) {
        menu = msg(cmsg(objc::class_named("NSMenu"), "alloc"), "init");
        set_object_prop(self, "menu", menu);
        objc::release(menu);
    }
    return menu;
}
std::int64_t popup_count(Id self, Sel) { return msg<std::int64_t>(popup_menu(self, nullptr), "numberOfItems"); }
Id popup_item_at(Id self, Sel, std::int64_t index) { return msg(popup_menu(self, nullptr), "itemAtIndex:", index); }
void popup_add_titled(Id self, Sel, Id title) {
    // The first item into an empty pop-up becomes its selection.
    if (popup_count(self, nullptr) == 0) set_number_prop(self, "indexOfSelectedItem", 0);
    msg(popup_menu(self, nullptr), "addItemWithTitle:action:keyEquivalent:", title, static_cast<Sel>(nullptr),
        string_utf8(""));
}
void popup_remove_all(Id self, Sel) {
    msg<void>(popup_menu(self, nullptr), "removeAllItems");
    set_number_prop(self, "indexOfSelectedItem", kNotFound);
}
std::int64_t popup_selected_index(Id self, Sel) {
    return popup_count(self, nullptr) > 0 ? static_cast<std::int64_t>(number_prop(self, "indexOfSelectedItem"))
                                          : kNotFound;
}
Id popup_selected(Id self, Sel) { return popup_item_at(self, nullptr, popup_selected_index(self, nullptr)); }
void popup_select_index(Id self, Sel, std::int64_t index) {
    set_number_prop(self, "indexOfSelectedItem", static_cast<double>(index));
}
void popup_select(Id self, Sel, Id item) {
    popup_select_index(self, nullptr, msg<std::int64_t>(popup_menu(self, nullptr), "indexOfItem:", item));
}

Id g_current_context = nullptr;

// Legacy (always shown) scrollers, at macOS's widths for each control size.
double scroller_width_for(Class, Sel, std::uint64_t control_size, std::int64_t) {
    return control_size == 0 ? 15.0 : 11.0;
}
double scroller_width(Class, Sel) { return 15.0; }
std::int64_t scroller_style(Class, Sel) { return 0; }
// A scroller keeps the direction of the frame it was made with, as on macOS.
Id scroller_init(Id self, Sel cmd, Rect frame) {
    static const Imp view_init = objc::find_imp(objc::class_named("NSView"), objc::sel_register("initWithFrame:"));
    self = reinterpret_cast<Id (*)(Id, Sel, Rect)>(view_init)(self, cmd, frame);
    if (self == nullptr) return nullptr;
    set_number_prop(self, "scrollsAcross", frame.size.width > frame.size.height);
    set_number_prop(self, "enabled", 1);
    return self;
}
float scroller_value(Id self, Sel) { return static_cast<float>(number_prop(self, "doubleValue")); }
void scroller_set_value(Id self, Sel, float value) { set_number_prop(self, "doubleValue", value); }

enum ScrollerPart : std::uint64_t { kDecrementPage = 1, kKnob = 2, kIncrementPage = 3, kKnobSlot = 6 };

Rect scroller_part(Id self, Sel, std::uint64_t part) {
    constexpr double kShortestKnob = 20;
    const Rect slot = msg<Rect>(self, "bounds");
    const bool across = number_prop(self, "scrollsAcross") != 0;
    const double length = across ? slot.size.width : slot.size.height;
    const double knob = std::clamp(length * std::clamp(number_prop(self, "knobProportion"), 0.0, 1.0),
                                   std::min(kShortestKnob, length), length);
    const double start = (length - knob) * std::clamp(number_prop(self, "doubleValue"), 0.0, 1.0);
    const auto span = [&](double from, double size) {
        return across ? rect_of(slot.origin.x + from, slot.origin.y, size, slot.size.height)
                      : rect_of(slot.origin.x, slot.origin.y + from, slot.size.width, size);
    };
    switch (part) {
    case kDecrementPage: return span(0, start);
    case kKnob: return span(start, knob);
    case kIncrementPage: return span(start + knob, length - start - knob);
    case kKnobSlot: return slot;
    default: return {};
    }
}

// Translucent greys, which show on light and dark backgrounds alike.
void scroller_fill(const cg::PathData& shape, double alpha) {
    if (g_current_context == nullptr) return;
    cg::fill_shape(object_prop(g_current_context, "CGContext"), shape, {0.5, 0.5, 0.5, alpha});
}
void scroller_draw_slot(Id, Sel, Rect slot, signed char) {
    cg::PathData shape;
    shape.rect(slot);
    scroller_fill(shape, 0.12);
}
void scroller_draw_knob(Id self, Sel) {
    if (number_prop(self, "knobProportion") >= 1) return;  // nothing to scroll
    constexpr double kMargin = 3, kPi = std::numbers::pi;
    const Rect part = scroller_part(self, nullptr, kKnob);
    const double x0 = part.origin.x + kMargin, y0 = part.origin.y + kMargin;
    const double x1 = part.origin.x + part.size.width - kMargin, y1 = part.origin.y + part.size.height - kMargin;
    if (x1 <= x0 || y1 <= y0) return;
    const double r = std::min(x1 - x0, y1 - y0) / 2;
    cg::PathData shape;
    shape.move({x0, y0 + r});
    shape.arc({x0 + r, y0 + r}, r, kPi, 1.5 * kPi, false);
    shape.arc({x1 - r, y0 + r}, r, 1.5 * kPi, 2 * kPi, false);
    shape.arc({x1 - r, y1 - r}, r, 0, 0.5 * kPi, false);
    shape.arc({x0 + r, y1 - r}, r, 0.5 * kPi, kPi, false);
    shape.close();
    scroller_fill(shape, 0.6);
}

// Thick, thin and pane-splitter dividers, as on macOS.
double split_divider(Id self, Sel) {
    switch (static_cast<std::int64_t>(number_prop(self, "dividerStyle"))) {
    case 2: return 1.0;
    case 3: return 10.0;
    default: return 9.0;
    }
}

double status_bar_thickness(Id, Sel) { return 22.0; }

// NSColorSpace: one shared object per named space.
Id color_space_named(const char* name, std::int64_t model, std::int64_t components) {
    static std::mutex lock;
    const std::lock_guard hold(lock);
    static std::map<std::string, Id> spaces;
    Id& space = spaces[name];
    if (space == nullptr) {
        space = msg(cmsg(objc::class_named("NSColorSpace"), "alloc"), "init");
        set_object_prop(space, "localizedName", string_utf8(name));
        set_number_prop(space, "colorSpaceModel", static_cast<double>(model));
        set_number_prop(space, "numberOfColorComponents", static_cast<double>(components));
        set_object_prop(space, "CGColorSpace", model == 0 ? cg::device_gray_space() : cg::device_rgb_space());
    }
    return space;
}
Id space_srgb(Class, Sel) { return color_space_named("sRGB IEC61966-2.1", 1, 3); }
Id space_generic_rgb(Class, Sel) { return color_space_named("Generic RGB", 1, 3); }
Id space_device_rgb(Class, Sel) { return color_space_named("Device RGB", 1, 3); }
Id space_extended_srgb(Class, Sel) { return color_space_named("Extended sRGB", 1, 3); }
Id space_display_p3(Class, Sel) { return color_space_named("Display P3", 1, 3); }
Id space_generic_gray(Class, Sel) { return color_space_named("Generic Gray", 0, 1); }
Id space_device_gray(Class, Sel) { return color_space_named("Device Gray", 0, 1); }
Id space_init_cg(Id self, Sel, Id cg_space) {
    set_object_prop(self, "CGColorSpace", cg_space);
    const cg::Model model = cg::space_model(cg_space);
    const bool plain = model != cg::kUnknown && model != cg::kPattern;
    set_number_prop(self, "colorSpaceModel", plain ? model : cg::kRgb);
    set_number_prop(self, "numberOfColorComponents", plain ? static_cast<double>(cg::model_components(model)) : 3);
    return self;
}

// NSGraphicsContext: wraps a CGContext; drawing state calls do nothing.
Id context_current(Class, Sel) { return g_current_context; }
void context_set_current(Class, Sel, Id context) {
    if (context != nullptr) objc::retain(context);
    if (g_current_context != nullptr) objc::release(g_current_context);
    g_current_context = context;
}
Id context_with_cg(Class cls, Sel, Id cg, signed char flipped) {
    Id context = msg(cmsg(cls, "alloc"), "init");
    set_object_prop(context, "CGContext", cg);
    set_number_prop(context, "flipped", flipped);
    return keep(context);
}
void context_class_noop(Class, Sel) {}

Id dragging_init(Id self, Sel, Id writer) {
    set_object_prop(self, "item", writer);
    return self;
}
void dragging_set_frame(Id self, Sel, Rect frame, Id contents) {
    msg<void>(self, "setDraggingFrame:", frame);
    set_object_prop(self, "contents", contents);
}

Id text_input_init(Id self, Sel, Id client) {
    set_link_prop(self, "client", client);
    return self;
}
// Qt asks for this as its focus moves between widgets, and cancels half-composed text only if there is one.
Id text_input_current(Class cls, Sel) {
    if (!host_displays()) return nullptr;
    static Id context = msg(cmsg(cls, "alloc"), "init");
    text_input_qt_focus_moved();
    return context;
}
signed char text_input_handle(Id, Sel, Id) { return text_input_finish() ? 1 : 0; }
void text_input_discard_marked(Id, Sel) { text_input_discard(); }

Id font_manager_convert(Id, Sel, Id font) { return font; }
void font_manager_set_selected(Id self, Sel, Id font, signed char) { set_object_prop(self, "selectedFont", font); }
Id font_manager_font(Id, Sel, Id family, std::uint64_t, std::int64_t, double size) {
    return family != nullptr ? cmsg<Id, Id, double>(objc::class_named("NSFont"), "fontWithName:size:", family, size)
                             : nullptr;
}
Id font_manager_localized(Id, Sel, Id family, Id face) { return face != nullptr ? face : family; }

// The status bar has no tray on the host, so items exist but are never shown.
Id status_item_with_length(Id, Sel, double length) {
    Id item = msg(cmsg(objc::class_named("NSStatusItem"), "alloc"), "init");
    set_number_prop(item, "length", length);
    set_number_prop(item, "visible", 1);
    Id button = msg(cmsg(objc::class_named("NSStatusBarButton"), "alloc"), "init");
    set_object_prop(item, "button", button);
    objc::release(button);
    return keep(item);
}
void status_bar_remove(Id, Sel, Id item) {
    if (item != nullptr) set_number_prop(item, "visible", 0);
}
void status_item_pop_up(Id, Sel, Id) {}
void menu_pop_up_context(Class, Sel, Id, Id, Id) {}
void cell_perform_click(Id, Sel, Rect, Id) {}

// Each print info owns one PrintCore object of each kind, made on first ask; the client calls PM* on them.
template <PrintKind kind>
void* print_info_pm(Id self, Sel) {
    static constexpr const char* keys[] = {nullptr, "pmSession", "pmPageFormat", "pmPrintSettings"};
    const char* key = keys[static_cast<int>(kind)];
    if (Id object = object_prop(self, key)) return object;
    Id object = new_print_object(kind);
    set_object_prop(self, key, object);
    objc::release(object);
    return object;
}

Id open_configuration(Class cls, Sel) {
    Id config = msg(cmsg(cls, "alloc"), "init");
    set_number_prop(config, "activates", 1);
    return keep(config);
}

}  // namespace

void define_menus() {
    Class root = &objc::g_nsobject_class;

    Builder menu("NSMenu", root);
    menu.ivar("_impl")
        .method("dealloc", menu_dealloc)
        .method("init", menu_init)
        .method("initWithTitle:", menu_init_title)
        .method("itemArray", menu_items)
        .method("setItemArray:", menu_set_items)
        .method("numberOfItems", menu_count)
        .method("itemAtIndex:", menu_item_at)
        .method("indexOfItem:", menu_index_of)
        .method("addItem:", menu_add)
        .method("insertItem:atIndex:", menu_insert)
        .method("removeItem:", menu_remove)
        .method("removeItemAtIndex:", menu_remove_at)
        .method("removeAllItems", menu_remove_all)
        .method("addItemWithTitle:action:keyEquivalent:", menu_add_titled)
        .method("insertItemWithTitle:action:keyEquivalent:atIndex:", menu_insert_titled)
        .method("itemWithTag:", menu_item_with_tag)
        .method("indexOfItemWithTag:", menu_index_with_tag)
        .method("itemWithTitle:", menu_item_with_title)
        .method("indexOfItemWithTitle:", menu_index_with_title)
        .method("indexOfItemWithSubmenu:", menu_index_with_submenu)
        .method("setSubmenu:forItem:", menu_set_submenu_for)
        .method("supermenu", menu_supermenu)
        .method("setSupermenu:", menu_set_supermenu)
        .method("popUpMenuPositioningItem:atLocation:inView:", menu_pop_up)
        .cmethod("popUpContextMenu:withEvent:forView:", menu_pop_up_context)
        .method("update", noop)
        .method("cancelTracking", noop)
        .method("cancelTrackingWithoutAnimation", noop)
        .method("sizeToFit", noop);
    add_fallback(menu);
    define_props(menu, {{"title", '@'},
                        {"delegate", 'w'},
                        {"font", '@'},
                        {"autoenablesItems", 'b'},
                        {"minimumWidth", 'd'},
                        {"showsStateColumn", 'b'},
                        {"highlightedItem", '@'},
                        {"userInterfaceLayoutDirection", 'i'}});
    menu.finish();

    Builder item("NSMenuItem", root);
    item.ivar("_impl")
        .method("dealloc", item_dealloc)
        .method("init", item_init)
        .method("initWithTitle:action:keyEquivalent:", item_init_title)
        .cmethod("separatorItem", item_separator)
        .method("menu", item_menu)
        .method("setMenu:", item_set_menu)
        .method("submenu", item_submenu)
        .method("setSubmenu:", item_set_submenu)
        .method("hasSubmenu", item_has_submenu)
        .method("parentItem", item_parent);
    add_fallback(item);
    define_props(item, {{"title", '@'},
                        {"attributedTitle", '@'},
                        {"action", 'i'},
                        {"target", 'w'},
                        {"keyEquivalent", '@'},
                        {"keyEquivalentModifierMask", 'i'},
                        {"enabled", 'b', "isEnabled"},
                        {"hidden", 'b', "isHidden"},
                        {"separatorItem", 'b', "isSeparatorItem"},
                        {"alternate", 'b', "isAlternate"},
                        {"allowsKeyEquivalentWhenHidden", 'b'},
                        {"state", 'i'},
                        {"tag", 'i'},
                        {"image", '@'},
                        {"onStateImage", '@'},
                        {"offStateImage", '@'},
                        {"mixedStateImage", '@'},
                        {"toolTip", '@'},
                        {"view", '@'},
                        {"representedObject", '@'},
                        {"indentationLevel", 'i'}});
    item.finish();

    Builder cell("NSCell", root);
    cell.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .method("initTextCell:", cell_init_text)
        .method("initImageCell:", cell_init_image)
        .method("controlView", cell_control_view)
        .method("setControlView:", cell_set_control_view)
        .method("drawWithFrame:inView:", cell_draw_in_view)
        .method("drawInteriorWithFrame:inView:", cell_draw_in_view)
        .method("performClickWithFrame:inView:", cell_perform_click);
    add_fallback(cell);
    define_props(cell, {{"title", '@'},
                        {"image", '@'},
                        {"font", '@'},
                        {"stringValue", '@'},
                        {"objectValue", '@'},
                        {"doubleValue", 'd'},
                        {"enabled", 'b', "isEnabled"},
                        {"highlighted", 'b', "isHighlighted"},
                        {"bordered", 'b', "isBordered"},
                        {"bezeled", 'b', "isBezeled"},
                        {"state", 'i'},
                        {"tag", 'i'},
                        {"controlSize", 'i'},
                        {"alignment", 'i'},
                        {"backgroundStyle", 'i'}});
    Class cell_class = cell.finish();

    Builder button_cell("NSButtonCell", cell_class);
    button_cell.method("drawBezelWithFrame:inView:", cell_draw_in_view);
    define_props(button_cell, {{"bezelStyle", 'i'}, {"buttonType", 'i'}, {"imagePosition", 'i'}});
    Class button_cell_class = button_cell.finish();

    Builder popup_cell("NSPopUpButtonCell", button_cell_class);
    popup_cell.method("initTextCell:pullsDown:", popup_cell_init);
    define_props(popup_cell,
                 {{"menu", '@'}, {"pullsDown", 'b'}, {"arrowPosition", 'i'}, {"altersStateOfSelectedItem", 'b'}});
    popup_cell.finish();

    value_class("NSStepperCell", cell_class,
                {{"minValue", 'd'}, {"maxValue", 'd'}, {"increment", 'd'}, {"valueWraps", 'b'}, {"autorepeat", 'b'}});

    Class control = objc::class_named("NSControl");
    Builder popup("NSPopUpButton", objc::class_named("NSButton"));
    popup.method("initWithFrame:pullsDown:", popup_init)
        .method("menu", popup_menu)
        .method("numberOfItems", popup_count)
        .method("itemAtIndex:", popup_item_at)
        .method("addItemWithTitle:", popup_add_titled)
        .method("removeAllItems", popup_remove_all)
        .method("indexOfSelectedItem", popup_selected_index)
        .method("selectedItem", popup_selected)
        .method("selectItemAtIndex:", popup_select_index)
        .method("selectItem:", popup_select);
    define_props(popup, {{"pullsDown", 'b'}, {"autoenablesItems", 'b'}, {"preferredEdge", 'i'}});
    popup.finish();

    value_class("NSComboBox", objc::class_named("NSTextField"),
                {{"numberOfVisibleItems", 'i'},
                 {"hasVerticalScroller", 'b'},
                 {"usesDataSource", 'b'},
                 {"completes", 'b'},
                 {"dataSource", 'w'},
                 {"itemHeight", 'd'}});
    value_class("NSSlider", control,
                {{"minValue", 'd'},
                 {"maxValue", 'd'},
                 {"altIncrementValue", 'd'},
                 {"numberOfTickMarks", 'i'},
                 {"tickMarkPosition", 'i'},
                 {"allowsTickMarkValuesOnly", 'b'},
                 {"sliderType", 'i'},
                 {"vertical", 'b', "isVertical"},
                 {"trackFillColor", '@'}});

    Builder scroller("NSScroller", control);
    scroller.cmethod("scrollerWidthForControlSize:scrollerStyle:", scroller_width_for)
        .cmethod("scrollerWidth", scroller_width)
        .cmethod("preferredScrollerStyle", scroller_style)
        .method("initWithFrame:", scroller_init)
        .method("floatValue", scroller_value)
        .method("setFloatValue:", scroller_set_value)
        .method("rectForPart:", scroller_part)
        .method("drawKnobSlotInRect:highlight:", scroller_draw_slot)
        .method("drawKnob", scroller_draw_knob);
    define_props(scroller, {{"knobProportion", 'd'},
                            {"scrollerStyle", 'i'},
                            {"knobStyle", 'i'},
                            {"controlSize", 'i'},
                            {"enabled", 'b', "isEnabled"}});
    scroller.finish();

    Builder split("NSSplitView", objc::class_named("NSView"));
    split.method("dividerThickness", split_divider).method("adjustSubviews", noop);
    define_props(split, {{"vertical", 'b', "isVertical"},
                         {"dividerStyle", 'i'},
                         {"delegate", 'w'},
                         {"arrangesAllSubviews", 'b'},
                         {"autosaveName", '@'}});
    split.finish();

    Builder status_bar("NSStatusBar", root);
    status_bar.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .cmethod("systemStatusBar", shared)
        .method("thickness", status_bar_thickness)
        .method("isVertical", no)
        .method("statusItemWithLength:", status_item_with_length)
        .method("removeStatusItem:", status_bar_remove);
    add_fallback(status_bar);
    status_bar.finish();

    Builder status_item("NSStatusItem", root);
    status_item.ivar("_impl").method("dealloc", ak_dealloc).method("popUpStatusItemMenu:", status_item_pop_up);
    add_fallback(status_item);
    define_props(status_item, {{"length", 'd'},
                               {"button", '@'},
                               {"menu", '@'},
                               {"visible", 'b', "isVisible"},
                               {"autosaveName", '@'},
                               {"behavior", 'i'}});
    status_item.finish();
    value_class("NSStatusBarButton", objc::class_named("NSButton"), {{"appearsDisabled", 'b'}});

    Builder drag_session("NSDraggingSession", root);
    drag_session.ivar("_impl").method("dealloc", ak_dealloc);
    add_fallback(drag_session);
    define_props(drag_session, {{"draggingFormation", 'i'},
                                {"animatesToStartingPositionsOnCancelOrFail", 'b'},
                                {"draggingLeaderIndex", 'i'},
                                {"draggingPasteboard", '@'},
                                {"draggingSequenceNumber", 'i'}});
    drag_session.finish();

    // Panels never open: their shared instances are nil and runs return cancel (0).
    for (const char* name : {"NSPrintPanel", "NSPageLayout"}) value_class(name, root, {});

    value_class("NSShadow", root, {{"shadowOffset", 's'}, {"shadowBlurRadius", 'd'}, {"shadowColor", '@'}});

    Builder space("NSColorSpace", root);
    space.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .method("initWithCGColorSpace:", space_init_cg)
        .cmethod("sRGBColorSpace", space_srgb)
        .cmethod("genericRGBColorSpace", space_generic_rgb)
        .cmethod("deviceRGBColorSpace", space_device_rgb)
        .cmethod("extendedSRGBColorSpace", space_extended_srgb)
        .cmethod("displayP3ColorSpace", space_display_p3)
        .cmethod("genericGrayColorSpace", space_generic_gray)
        .cmethod("deviceGrayColorSpace", space_device_gray);
    add_fallback(space);
    define_props(
        space,
        {{"localizedName", '@'}, {"colorSpaceModel", 'i'}, {"numberOfColorComponents", 'i'}, {"CGColorSpace", '@'}});
    space.finish();

    Builder context("NSGraphicsContext", root);
    context.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .cmethod("currentContext", context_current)
        .cmethod("setCurrentContext:", context_set_current)
        .cmethod("graphicsContextWithCGContext:flipped:", context_with_cg)
        .cmethod("saveGraphicsState", context_class_noop)
        .cmethod("restoreGraphicsState", context_class_noop)
        .method("saveGraphicsState", noop)
        .method("restoreGraphicsState", noop)
        .method("flushGraphics", noop);
    add_fallback(context);
    define_props(context, {{"CGContext", '@'},
                           {"flipped", 'b', "isFlipped"},
                           {"shouldAntialias", 'b'},
                           {"imageInterpolation", 'i'},
                           {"compositingOperation", 'i'}});
    context.finish();

    Builder font_manager("NSFontManager", root);
    font_manager.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .cmethod("sharedFontManager", shared)
        .method("setSelectedFont:isMultiple:", font_manager_set_selected)
        .method("convertFont:", font_manager_convert)
        .method("fontWithFamily:traits:weight:size:", font_manager_font)
        .method("localizedNameForFamily:face:", font_manager_localized);
    add_fallback(font_manager);
    define_props(font_manager, {{"target", 'w'}, {"action", 'i'}, {"delegate", 'w'}, {"selectedFont", '@'}});
    font_manager.finish();

    Builder print_info("NSPrintInfo", root);
    print_info.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .cmethod("sharedPrintInfo", shared)
        .method("PMPageFormat", print_info_pm<PrintKind::page_format>)
        .method("PMPrintSession", print_info_pm<PrintKind::session>)
        .method("PMPrintSettings", print_info_pm<PrintKind::settings>);
    add_fallback(print_info);
    define_props(print_info, {{"paperSize", 's'},
                              {"orientation", 'i'},
                              {"topMargin", 'd'},
                              {"bottomMargin", 'd'},
                              {"leftMargin", 'd'},
                              {"rightMargin", 'd'},
                              {"printer", '@'},
                              {"jobDisposition", '@'}});
    print_info.finish();

    Builder dragging("NSDraggingItem", root);
    dragging.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .method("initWithPasteboardWriter:", dragging_init)
        .method("setDraggingFrame:contents:", dragging_set_frame);
    add_fallback(dragging);
    define_props(dragging, {{"item", '@'}, {"draggingFrame", 'r'}, {"imageComponentsProvider", '@'}});
    dragging.finish();

    Builder text_input("NSTextInputContext", root);
    text_input.ivar("_impl")
        .method("dealloc", ak_dealloc)
        .method("initWithClient:", text_input_init)
        .cmethod("currentInputContext", text_input_current)
        .method("handleEvent:", text_input_handle)
        .method("activate", noop)
        .method("deactivate", noop)
        .method("discardMarkedText", text_input_discard_marked)
        .method("invalidateCharacterCoordinates", noop);
    add_fallback(text_input);
    define_props(text_input, {{"client", 'w'}, {"acceptsGlyphInfo", 'b'}, {"allowedInputSourceLocales", '@'}});
    text_input.finish();

    Builder open_config("NSWorkspaceOpenConfiguration", root);
    open_config.ivar("_impl").method("dealloc", ak_dealloc).cmethod("configuration", open_configuration);
    add_fallback(open_config);
    define_props(open_config, {{"activates", 'b'},
                               {"arguments", '@'},
                               {"environment", '@'},
                               {"promptsUserIfNeeded", 'b'},
                               {"addsToRecentItems", 'b'},
                               {"hides", 'b'}});
    open_config.finish();
}

}  // namespace nightcap::darwin::ak
