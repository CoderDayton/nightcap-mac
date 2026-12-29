// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ak_title_row.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "ak_qt_object.h"
#include "foundation/fnd.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coregraphics.h"

namespace nightcap::darwin::ak {
namespace {

bool g_wanted = false;

struct QtPoint {
    int x, y;
};
// Both are a QPaintDevice with one pointer.
struct QtImage {
    alignas(8) std::byte bytes[32];
};
using QtPixmap = QtImage;

struct Qt {
    bool (*listen)(int callback, bool (*)(void**));
    void* (*allocate)(std::size_t);
    void (*make_string)(QtString*, const char*, int);
    void* (*top_level)(const void* widget);
    void* (*widget_of)(std::uint64_t view);
    void* (*child_at)(const void* widget, const QtPoint*);
    QtPoint (*map_from)(const void* widget, const void* parent, const QtPoint*);
    void (*show)(void* widget);
    void (*set_style_sheet)(void* widget, const QtString*);
    void* (*action_at)(const void* bar, const QtPoint*);
    void* (*corner)(const void* bar, int corner);
    void (*set_corner)(void* bar, void* widget, int corner);
    void (*make_label)(void* label, void* parent, int flags);
    void (*set_picture)(void* label, const QtPixmap*);
    void (*make_image)(QtImage*, const unsigned char*, int, int, int stride, int format, void (*)(void*), void*);
    void (*free_image)(QtImage*);
    QtPixmap (*picture_of)(const QtImage*, int flags);
    void (*free_picture)(QtPixmap*);
    void (*set_density)(QtPixmap*, double);
};
std::optional<Qt> g_qt;

std::optional<Qt> find_qt() {
    Qt qt{};
    const bool found =
        find(qt.listen, "__ZN9QInternal16registerCallbackENS_8CallbackEPFbPPvE") && find(qt.allocate, "__Znwm") &&
        find(qt.make_string, "__ZN7QString15fromUtf8_helperEPKci") && find(qt.top_level, "__ZNK7QWidget6windowEv") &&
        find(qt.widget_of, "__ZN7QWidget4findEy") && find(qt.child_at, "__ZNK7QWidget7childAtERK6QPoint") &&
        find(qt.map_from, "__ZNK7QWidget7mapFromEPKS_RK6QPoint") && find(qt.show, "__ZN7QWidget4showEv") &&
        find(qt.set_style_sheet, "__ZN7QWidget13setStyleSheetERK7QString") &&
        find(qt.action_at, "__ZNK8QMenuBar8actionAtERK6QPoint") &&
        find(qt.corner, "__ZNK8QMenuBar12cornerWidgetEN2Qt6CornerE") &&
        find(qt.set_corner, "__ZN8QMenuBar15setCornerWidgetEP7QWidgetN2Qt6CornerE") &&
        find(qt.make_label, "__ZN6QLabelC1EP7QWidget6QFlagsIN2Qt10WindowTypeEE") &&
        find(qt.set_picture, "__ZN6QLabel9setPixmapERK7QPixmap") &&
        find(qt.make_image, "__ZN6QImageC1EPKhiiiNS_6FormatEPFvPvES3_") && find(qt.free_image, "__ZN6QImageD1Ev") &&
        find(qt.picture_of, "__ZN7QPixmap9fromImageERK6QImage6QFlagsIN2Qt19ImageConversionFlagEE") &&
        find(qt.free_picture, "__ZN7QPixmapD1Ev") && find(qt.set_density, "__ZN7QPixmap19setDevicePixelRatioEd");
    return found ? std::optional(qt) : std::nullopt;
}

constexpr int kWidth = 72, kHeight = 20;
constexpr double kFirst = 16, kApart = 20, kRadius = 6;
constexpr int kButtons = 3;

struct Look {
    double scale = 1;
    bool hovered = false, active = true;
    auto operator<=>(const Look&) const = default;
};

double distance_to_line(double x, double y, double ax, double ay, double bx, double by) {
    const double dx = bx - ax, dy = by - ay;
    const double along = std::clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
    return std::hypot(x - ax - along * dx, y - ay - along * dy);
}
// From the middle of a button to its cross, dash or plus.
double distance_to_symbol(int button, double x, double y) {
    constexpr double kCross = 2.3, kLine = 3.2;
    if (button == 0) {
        return std::min(distance_to_line(x, y, -kCross, -kCross, kCross, kCross),
                        distance_to_line(x, y, -kCross, kCross, kCross, -kCross));
    }
    const double dash = distance_to_line(x, y, -kLine, 0, kLine, 0);
    return button == 1 ? dash : std::min(dash, distance_to_line(x, y, 0, -kLine, 0, kLine));
}

// Premultiplied 0xAARRGGBB.
std::vector<std::uint32_t> draw_buttons(const Look& look, int width, int height) {
    struct Color {
        double r, g, b, a;
    };
    constexpr std::array<Color, kButtons> kFills{{{255, 95, 87, 1}, {254, 188, 46, 1}, {40, 200, 64, 1}}};
    constexpr Color kIdle{128, 128, 128, 0.5};
    constexpr double kSymbol = 0.55, kSymbolHalf = 0.6;
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const double x = (static_cast<double>(i % static_cast<std::size_t>(width)) + 0.5) / look.scale;
        const double y = (static_cast<double>(i / static_cast<std::size_t>(width)) + 0.5) / look.scale;
        const int button = std::clamp(static_cast<int>(std::lround((x - kFirst) / kApart)), 0, kButtons - 1);
        const double from_x = x - kFirst - button * kApart, from_y = y - kHeight / 2.0;
        const auto cover = [&](double inside) { return std::clamp(inside * look.scale + 0.5, 0.0, 1.0); };
        const Color fill = look.active || look.hovered ? kFills[static_cast<std::size_t>(button)] : kIdle;
        const double alpha = fill.a * cover(kRadius - std::hypot(from_x, from_y));
        const double shade =
            look.hovered ? 1 - kSymbol * cover(kSymbolHalf - distance_to_symbol(button, from_x, from_y)) : 1;
        const auto channel = [](double value) { return static_cast<std::uint32_t>(std::lround(value)); };
        pixels[i] = channel(alpha * 255) << 24 | channel(fill.r * shade * alpha) << 16 |
                    channel(fill.g * shade * alpha) << 8 | channel(fill.b * shade * alpha);
    }
    return pixels;
}

std::optional<int> button_at(double x, double y) {
    constexpr double kReach = 8;
    for (int button = 0; button < kButtons; ++button) {
        if (std::hypot(x - kFirst - button * kApart, y - kHeight / 2.0) <= kReach) return button;
    }
    return std::nullopt;
}

struct Row {
    void* label;
    Look look;
    std::optional<int> pressed;
};
std::vector<Row> g_rows;

Id window_of(const void* widget) {
    const auto view = reinterpret_cast<Id>(data_of(g_qt->top_level(widget)).window);
    return view != nullptr ? msg(view, "window") : nullptr;
}

void show_look(Row& row) {
    // A pixmap may go on using the pixels it was made from.
    static std::map<Look, std::vector<std::uint32_t>> drawn;
    if (const Id window = window_of(row.label); window != nullptr)
        row.look.scale = std::max(1.0, appkit_backend().window_scale(S(window).backend_id));
    const int width = static_cast<int>(std::lround(kWidth * row.look.scale));
    const int height = static_cast<int>(std::lround(kHeight * row.look.scale));
    const auto [entry, fresh] = drawn.try_emplace(row.look);
    if (fresh) entry->second = draw_buttons(row.look, width, height);
    constexpr int kPremultipliedArgb = 6;
    QtImage image;
    g_qt->make_image(&image, reinterpret_cast<const unsigned char*>(entry->second.data()), width, height, width * 4,
                     kPremultipliedArgb, nullptr, nullptr);
    QtPixmap picture = g_qt->picture_of(&image, 0);
    g_qt->set_density(&picture, row.look.scale);
    g_qt->set_picture(row.label, &picture);
    g_qt->free_picture(&picture);
    g_qt->free_image(&image);
}

void add_buttons(void* bar) {
    constexpr int kTopLeft = 0;
    constexpr std::size_t kLabelSize = 0x30;
    const Id window = window_of(bar);
    void* const corner = g_qt->corner(bar, kTopLeft);
    // A bar with a corner widget of its own has no room for the buttons, so its window keeps its frame.
    if (corner != nullptr && !std::ranges::contains(g_rows, corner, &Row::label)) return;
    if (window == nullptr || !take_title_bar(window) || corner != nullptr) return;
    void* const label = g_qt->allocate(kLabelSize);
    g_qt->make_label(label, bar, 0);
    constexpr std::string_view kSheet = "background: transparent; border: none; margin: 0px; padding: 0px;";
    static const QtString sheet = [&] {
        QtString made{};
        g_qt->make_string(&made, kSheet.data(), static_cast<int>(kSheet.size()));
        return made;
    }();
    g_qt->set_style_sheet(label, &sheet);
    Row& row = g_rows.emplace_back(Row{label, {.active = key_window() == window}, std::nullopt});
    show_look(row);
    g_qt->set_corner(bar, label, kTopLeft);
    g_qt->show(label);
}

void press(Id window, int button) {
    if (button == 0) {
        // Qt doesn't know of a sheet or panel that isn't its own.
        if (!blocked_by_modal(window)) msg<void>(window, "performClose:", static_cast<Id>(nullptr));
        return;
    }
    if (button == 1) return msg<void>(window, "miniaturize:", static_cast<Id>(nullptr));
    msg<void>(window, S(window).fullscreen ? "toggleFullScreen:" : "zoom:", static_cast<Id>(nullptr));
}

// Of QEvent::Type.
constexpr std::uint16_t kButtonPress = 2, kButtonRelease = 3, kDoubleClick = 4, kEnter = 10, kLeave = 11, kDestroy = 16,
                        kShow = 17, kActivate = 24, kDeactivate = 25;

struct QtMouseEvent {
    QtEvent event;
    std::uint64_t time;
    double x, y;
    double window_x, window_y, screen_x, screen_y;
    int button;
};
static_assert(offsetof(QtMouseEvent, x) == 32 && offsetof(QtMouseEvent, button) == 80);
constexpr int kLeftButton = 1;

// True when the event is the buttons' own.
bool label_event(std::size_t index, const void* event, std::uint16_t type) {
    Row& row = g_rows[index];
    const Look before = row.look;
    switch (type) {
    case kEnter: row.look.hovered = true; break;
    case kLeave: row.look.hovered = false; break;
    case kActivate: row.look.active = true; break;
    case kDeactivate: row.look.active = false; break;
    case kDestroy: g_rows.erase(g_rows.begin() + static_cast<std::ptrdiff_t>(index)); return false;
    case kButtonPress:
    case kDoubleClick: {
        const auto* mouse = static_cast<const QtMouseEvent*>(event);
        if (mouse->button == kLeftButton) row.pressed = button_at(mouse->x, mouse->y);
        return true;
    }
    case kButtonRelease: {
        const auto* mouse = static_cast<const QtMouseEvent*>(event);
        if (mouse->button != kLeftButton) return true;
        const std::optional<int> pressed = std::exchange(row.pressed, std::nullopt);
        const Id window = window_of(row.label);
        // Closing may delete the label.
        if (pressed && pressed == button_at(mouse->x, mouse->y) && window != nullptr) press(window, *pressed);
        return true;
    }
    default: return false;
    }
    if (row.look != before) show_look(row);
    return false;
}

// Runs before every Qt event, on any thread; these types only come on the main one.
bool before_qt_event(void** call) {
    void* const object = call[0];
    const std::uint16_t type = static_cast<const QtEvent*>(call[1])->type;
    if (type > kDeactivate) return false;
    if (type == kShow) {
        if (is_a(object, "QMenuBar")) add_buttons(object);
        return false;
    }
    constexpr std::uint32_t kOurs = 1U << kButtonPress | 1U << kButtonRelease | 1U << kDoubleClick | 1U << kEnter |
                                    1U << kLeave | 1U << kDestroy | 1U << kActivate | 1U << kDeactivate;
    if ((kOurs >> type & 1U) == 0) return false;
    const auto row = std::ranges::find(g_rows, object, &Row::label);
    if (row == g_rows.end()) return false;
    const bool taken = label_event(static_cast<std::size_t>(row - g_rows.begin()), call[1], type);
    if (taken) *static_cast<bool*>(call[2]) = true;
    return taken;
}

}  // namespace

void watch_for_menu_bars() {
    if (!g_wanted || g_qt || !(g_qt = find_qt())) return;
    g_qt->listen(kEventNotifyCallback, &before_qt_event);
}

bool on_title_row(Id window, double x, double y) {
    if (!g_qt || S(window).content_view == nullptr) return false;
    const void* const top = g_qt->widget_of(reinterpret_cast<std::uint64_t>(S(window).content_view));
    if (top == nullptr) return false;
    const QtPoint at{static_cast<int>(x), static_cast<int>(y)};
    void* const under = g_qt->child_at(top, &at);
    if (under == nullptr || !is_a(under, "QMenuBar")) return false;
    const QtPoint in_bar = g_qt->map_from(under, top, &at);
    return g_qt->action_at(under, &in_bar) == nullptr;
}

}  // namespace nightcap::darwin::ak

namespace nightcap::darwin::appkit {

void use_mac_title_bar() { ak::g_wanted = true; }

}  // namespace nightcap::darwin::appkit
