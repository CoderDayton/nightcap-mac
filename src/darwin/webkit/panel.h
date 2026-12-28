// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "appkit/ak.h"
#include "nightcap/webview/panel_display.h"

namespace nightcap::darwin::webkit {

// A web view whose page shows inside its own window: the browser helper paints into a private display, and the view's
// events go there. Main thread only.
class Panel final : public ak::Overlay {
public:
    // Gives WKWebView its event methods the first time, so an app without panels keeps the plain class.
    static Result<std::unique_ptr<Panel>> open(fnd::Id view);
    ~Panel() override;

    UniqueFd take_client() { return display_->take_client(); }
    int wake_fd() const { return display_->wake_fd(); }
    void dispatch() { display_->dispatch(); }

    void placed(std::optional<ak::Size> size, double scale) override;
    void paint(std::uint32_t* pixels, int width, int height, int x, int y, graphics::Box box) override;
    void pointer_left() override;
    void keys_left() override { focus(false); }
    void keyboard_layout_changed() override { display_->set_keymap(read_keymap()); }

    void focus(bool focused);
    void mouse(fnd::Id event, std::uint32_t button, bool down);
    void move(fnd::Id event);
    void scroll(fnd::Id event);
    void key(fnd::Id event, bool down);
    void modifier_key(fnd::Id event);
    void paste();

    // On the screen, as AppKit asks for it.
    ak::Rect caret() const;
    bool composing() const { return !composed_.empty(); }
    void compose(std::string text, fnd::NSRange selected);
    void insert(std::string_view text);
    void finish_composing();

private:
    explicit Panel(fnd::Id view) : view_(view) {}
    std::string read_keymap();
    void follow_modifiers(fnd::Id event);
    void show_cursor(std::uint32_t shape);

    fnd::Id view_;
    std::unique_ptr<webview::PanelDisplay> display_;
    std::set<std::uint32_t> modifier_keys_;
    std::set<std::uint32_t> compose_keys_;  // Mac key codes.
    std::uint32_t held_ = 0, locked_ = 0;
    std::uint32_t cursor_ = 1;
    bool pointer_inside_ = false;
    std::string composed_;  // What an input method has not settled on yet.
};

}  // namespace nightcap::darwin::webkit
