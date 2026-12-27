// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "nightcap/base/fd.h"
#include "nightcap/base/result.h"
#include "nightcap/graphics/damage.h"

namespace nightcap::webview {

struct PanelSize {
    int width = 0, height = 0;
    double scale = 1;
    friend bool operator==(const PanelSize&, const PanelSize&) = default;
};

struct PanelTarget {
    std::uint32_t* pixels = nullptr;
    int width = 0, height = 0;
    int x = 0, y = 0;
};

// A private Wayland display with one client, the browser helper. It keeps the page's picture for the app to draw into
// a window of its own and passes the app's input on, in points and Linux input codes. Main thread only.
class PanelDisplay {
public:
    struct Host {
        std::function<void()> changed;
        // A wp_cursor_shape_device_v1 shape; 0 hides the pointer.
        std::function<void(std::uint32_t)> cursor;
        std::function<std::string()> clipboard;
        std::function<void(std::string)> copied;
        std::function<void(std::string)> copied_image;  // a PNG
    };

    static Result<std::unique_ptr<PanelDisplay>> open(PanelSize size, std::string keymap, Host host);
    ~PanelDisplay();

    UniqueFd take_client();
    int wake_fd() const;
    void dispatch();
    bool alive() const;

    void resize(PanelSize size);
    void set_visible(bool visible);
    void set_focused(bool focused);
    void set_keymap(std::string keymap);

    void motion(double x, double y);
    void leave();
    void button(std::uint32_t button, bool down);
    // Down and right are positive: points when `precise`, wheel notches otherwise.
    void scroll(double dx, double dy, bool precise);
    void modifiers(std::uint32_t held, std::uint32_t locked);
    void key(std::uint32_t key, bool down);

    // Where the page's text cursor is, in points from the panel's top-left, while an input method may type there.
    std::optional<graphics::Box> caret() const;
    // An input method's unfinished text, with its cursor or selection in bytes, then the text it settled on.
    void compose(std::string_view text, int cursor_begin, int cursor_end);
    void insert(std::string_view text);

    // In pixels from the panel's top-left.
    graphics::Damage take_damage();
    void draw(const PanelTarget& target, graphics::Box box) const;

private:
    class Server;
    explicit PanelDisplay(std::unique_ptr<Server> server);
    std::unique_ptr<Server> server_;
};

}  // namespace nightcap::webview
