// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ak_title_row.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "foundation/fnd.h"
#include "nightcap/darwin/appkit.h"

namespace nightcap::darwin::ak {
namespace {

bool g_wanted = false, g_on_right = false;

constexpr std::size_t kButtons = 3;
// NSWindowButton numbers: 0 closes, 1 minimizes, 2 zooms.
constexpr std::array<std::size_t, kButtons> kLeftOrder{0, 1, 2}, kRightOrder{1, 2, 0};
const std::array<std::size_t, kButtons>& order() { return g_on_right ? kRightOrder : kLeftOrder; }
constexpr double kWidth = 72, kHeight = 28;
constexpr double kFirst = 16, kApart = 20, kRadius = 6, kButtonSize = 14;

struct Look {
    double scale = 1, height = kHeight;
    bool hovered = false, active = true;
    std::array<bool, kButtons> hidden{}, enabled{};
    std::optional<std::uint32_t> under;  // 0xRRGGBB, where a view can't be see-through.
    bool operator==(const Look&) const = default;
};

double distance_to_line(double x, double y, double ax, double ay, double bx, double by) {
    const double dx = bx - ax, dy = by - ay;
    const double along = std::clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
    return std::hypot(x - ax - along * dx, y - ay - along * dy);
}
// From the middle of a button to its cross, dash or plus.
double distance_to_symbol(std::size_t button, double x, double y) {
    constexpr double kCross = 2.3, kLine = 3.2;
    if (button == 0) {
        return std::min(distance_to_line(x, y, -kCross, -kCross, kCross, kCross),
                        distance_to_line(x, y, -kCross, kCross, kCross, -kCross));
    }
    const double dash = distance_to_line(x, y, -kLine, 0, kLine, 0);
    return button == 1 ? dash : std::min(dash, distance_to_line(x, y, 0, -kLine, 0, kLine));
}

int pixels(double points, double scale) { return static_cast<int>(std::lround(points * scale)); }

// Premultiplied 0xAARRGGBB.
std::vector<std::uint32_t> draw_buttons(const Look& look) {
    struct Color {
        double r, g, b, a;
    };
    constexpr std::array<Color, kButtons> kFills{{{255, 95, 87, 1}, {254, 188, 46, 1}, {40, 200, 64, 1}}};
    constexpr Color kIdle{128, 128, 128, 0.5};
    constexpr double kSymbol = 0.55, kSymbolHalf = 0.6;
    const auto width = static_cast<std::size_t>(pixels(kWidth, look.scale));
    std::vector<std::uint32_t> out(width * static_cast<std::size_t>(pixels(look.height, look.scale)));
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double x = (static_cast<double>(i % width) + 0.5) / look.scale;
        const double y = (static_cast<double>(i / width) + 0.5) / look.scale;
        const auto spot = static_cast<std::size_t>(std::clamp(std::round((x - kFirst) / kApart), 0.0, kButtons - 1.0));
        const double from_x = x - kFirst - static_cast<double>(spot) * kApart, from_y = y - look.height / 2;
        const std::size_t button = order()[spot];
        const auto cover = [&](double inside) { return std::clamp(inside * look.scale + 0.5, 0.0, 1.0); };
        const bool lit = look.enabled[button] && (look.active || look.hovered);
        const Color fill = lit ? kFills[button] : kIdle;
        const double alpha = look.hidden[button] ? 0 : fill.a * cover(kRadius - std::hypot(from_x, from_y));
        const double shade = look.hovered && look.enabled[button]
                                 ? 1 - kSymbol * cover(kSymbolHalf - distance_to_symbol(button, from_x, from_y))
                                 : 1;
        const auto channel = [&](double value, int shift) {
            const double behind = look.under ? (*look.under >> shift & 0xff) * (1 - alpha) : 0;
            return static_cast<std::uint32_t>(std::lround(value * shade * alpha + behind)) << shift;
        };
        const auto solid = static_cast<std::uint32_t>(std::lround((look.under ? 1 : alpha) * 255));
        out[i] = solid << 24 | channel(fill.r, 16) | channel(fill.g, 8) | channel(fill.b, 0);
    }
    return out;
}

bool window_is_active(Id window) {
    Id key = key_window();
    while (key != nullptr && S(key).popup_of != nullptr) key = S(key).popup_of;
    return key == window;
}

// The height of the row under the buttons: the innermost short view at the top left of `around`.
std::optional<double> row_height(Id around) {
    constexpr double kLeast = 20, kMost = 60;
    const std::vector<Id>& views = S(around).subviews;
    for (auto it = views.rbegin(); it != views.rend(); ++it) {
        Rect at;
        if (!view_shown(*it, at) || at.origin.y > 0.5 || at.origin.x > kFirst || at.size.width < kWidth) continue;
        if (const std::optional<double> inner = row_height(*it)) return inner;
        if (at.size.height >= kLeast && at.size.height <= kMost) return at.size.height;
    }
    return std::nullopt;
}

class Row final : public Overlay {
public:
    explicit Row(Id window) : window_(window) {
        const auto make = [](const char* name) {
            return msg<Id>(cmsg(objc::class_named(name), "alloc"), "initWithFrame:", Rect{});
        };
        view_ = make("NSView");
        for (Id& button : buttons_) {
            button = make("NSButton");
            msg<void, signed char>(button, "setEnabled:", 1);
            msg<void>(view_, "addSubview:", button);
        }
        move();
        place(kHeight);
        set_overlay(view_, this);
    }
    ~Row() override {
        set_overlay(view_, nullptr);
        S(view_).superview = nullptr;
        S(view_).window = nullptr;
        for (Id button : buttons_) {
            S(button).window = nullptr;
            objc::release(button);
        }
        objc::release(view_);
    }
    Row(const Row&) = delete;
    Row& operator=(const Row&) = delete;

    Id window() const { return window_; }
    Id button(std::size_t which) const { return buttons_[which]; }
    bool held() const { return pressed_.has_value(); }

    // The content view doesn't list this one among its subviews, as a Mac's title bar isn't one: it stays above them
    // all, and the client doesn't find it.
    void move() {
        S(view_).superview = S(window_).content_view;
        S(view_).window = window_;
        for (Id button : buttons_) S(button).window = window_;
    }

    void follow(bool views_changed) {
        const State& s = S(window_);
        if (!s.visible || s.content_view == nullptr) return;
        if (std::exchange(fullscreen_, s.fullscreen) != s.fullscreen) {
            for (Id button : buttons_) msg<void, signed char>(button, "setHidden:", s.fullscreen);
            post("NSWindowDidUpdateNotification", window_);
        }
        if (views_changed && !s.fullscreen) {
            const double height = row_height(s.content_view).value_or(kHeight);
            const bool moved = g_on_right && S(s.content_view).frame.size.width != window_width_;
            if (height != look_.height || moved) {
                place(height);
                // Studio measures the buttons again when it hears this.
                post("NSWindowDidUpdateNotification", window_);
            }
        }
        refresh();
    }
    void hover(bool inside) {
        if (std::exchange(look_.hovered, inside) != inside) refresh();
    }
    bool contains(double x, double y) const {
        x -= left();
        return !fullscreen_ && x >= kFirst - kApart / 2 && x < kFirst + kApart * (kButtons - 0.5) && y >= 0 &&
               y < look_.height;
    }
    bool press(double x, double y) {
        pressed_ = button_at(x, y);
        return pressed_.has_value();
    }
    // The button to act on, once the row may go away.
    std::optional<std::size_t> release(double x, double y) {
        const std::optional<std::size_t> pressed = std::exchange(pressed_, std::nullopt);
        return pressed == button_at(x, y) && look_.enabled[*pressed] ? pressed : std::nullopt;
    }

    void placed(std::optional<Size>, double) override {}
    void paint(std::uint32_t*, int, int, int, int, graphics::Box) override {}
    std::optional<Picture> picture() const override {
        return Picture{
            picture_.data(), pixels(kWidth, drawn_.scale), pixels(drawn_.height, drawn_.scale),
            drawn_.under.has_value()};
    }
    void pointer_left() override {}
    void keys_left() override {}
    void keyboard_layout_changed() override {}

private:
    std::optional<std::size_t> button_at(double x, double y) const {
        constexpr double kReach = 8;
        for (std::size_t i = 0; i < kButtons; ++i) {
            const std::size_t button = order()[i];
            const bool there = !look_.hidden[button] && !fullscreen_;
            const double middle = left() + kFirst + static_cast<double>(i) * kApart;
            if (there && std::hypot(x - middle, y - look_.height / 2) <= kReach) return button;
        }
        return std::nullopt;
    }
    double left() const { return g_on_right ? std::max(0.0, window_width_ - kWidth) : 0; }
    void place(double height) {
        look_.height = height;
        const Id content = S(window_).content_view;
        window_width_ = content != nullptr ? S(content).frame.size.width : 0;
        const bool flipped = content == nullptr || msg<signed char>(content, "isFlipped") != 0;
        const double y = flipped ? 0 : S(content).frame.size.height - height;
        msg<void>(view_, "setFrame:", rect_of(left(), y, kWidth, height));
        for (std::size_t i = 0; i < kButtons; ++i) {
            const double x = kFirst + static_cast<double>(i) * kApart - kButtonSize / 2;
            msg<void>(buttons_[order()[i]],
                      "setFrame:", rect_of(x, (height - kButtonSize) / 2, kButtonSize, kButtonSize));
        }
    }
    void refresh() {
        look_.scale = std::max(1.0, appkit_backend().window_scale(S(window_).backend_id));
        look_.active = window_is_active(window_);
        look_.under = appkit_backend().views_blend() ? std::nullopt : std::optional(title_bar_color(window_));
        for (std::size_t i = 0; i < kButtons; ++i) {
            look_.hidden[i] = msg<signed char>(buttons_[i], "isHidden") != 0;
            look_.enabled[i] = msg<signed char>(buttons_[i], "isEnabled") != 0;
        }
        if (!picture_.empty() && look_ == drawn_) return;
        picture_ = draw_buttons(look_);
        drawn_ = look_;
        graphics::Damage all;
        all.Add({0, 0, pixels(kWidth, look_.scale), pixels(look_.height, look_.scale)});
        overlay_changed(view_, all);
    }

    Id window_;
    Id view_ = nullptr;
    std::array<Id, kButtons> buttons_{};
    Look look_, drawn_;
    std::vector<std::uint32_t> picture_;
    std::optional<std::size_t> pressed_;
    double window_width_ = 0;
    bool fullscreen_ = false;
};
std::vector<std::unique_ptr<Row>> g_rows;

Row* row_of(Id window) {
    const auto row = std::ranges::find(g_rows, window, [](const auto& held) { return held->window(); });
    return row != g_rows.end() ? row->get() : nullptr;
}

}  // namespace

bool mac_title_bar_wanted() { return g_wanted; }

void add_title_buttons(Id window) {
    if (row_of(window) == nullptr) g_rows.push_back(std::make_unique<Row>(window));
}
void remove_title_buttons(Id window) {
    std::erase_if(g_rows, [&](const auto& row) { return row->window() == window; });
}
void move_title_buttons(Id window) {
    if (Row* const row = row_of(window)) row->move();
}
Id title_button(Id window, std::int64_t which) {
    // Studio only leaves room on the left, so on the right it must not hear of them.
    const Row* const row = g_on_right ? nullptr : row_of(window);
    if (row == nullptr || which < 0 || which >= static_cast<std::int64_t>(kButtons)) return nullptr;
    return row->button(static_cast<std::size_t>(which));
}
void follow_title_buttons(bool views_changed) {
    for (std::size_t i = 0; i < g_rows.size(); ++i) g_rows[i]->follow(views_changed);
}

void hover_title_buttons(Id window, double x, double y) {
    for (const auto& row : g_rows) row->hover(row->window() == window && row->contains(x, y));
}
bool press_title_button(Id window, double x, double y) {
    Row* const row = row_of(window);
    return row != nullptr && row->press(x, y);
}
bool title_button_is_held() { return std::ranges::any_of(g_rows, &Row::held, &std::unique_ptr<Row>::operator*); }
bool release_title_button(double x, double y) {
    const auto held = std::ranges::find_if(g_rows, [](const auto& row) { return row->held(); });
    if (held == g_rows.end()) return false;
    const Id window = (*held)->window();
    const std::optional<std::size_t> button = (*held)->release(x, y);
    if (!button) return true;
    if (*button == 0) {
        // Qt doesn't know of a sheet or panel that isn't its own.
        if (!blocked_by_modal(window)) msg<void>(window, "performClose:", static_cast<Id>(nullptr));
    } else if (*button == 1) {
        msg<void>(window, "miniaturize:", static_cast<Id>(nullptr));
    } else {
        msg<void>(window, "zoom:", static_cast<Id>(nullptr));
    }
    return true;
}

}  // namespace nightcap::darwin::ak

namespace nightcap::darwin::appkit {

void use_mac_title_bar(bool on_right) {
    ak::g_wanted = true;
    ak::g_on_right = on_right;
}

}  // namespace nightcap::darwin::appkit
