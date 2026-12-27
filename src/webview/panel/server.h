// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "nightcap/webview/panel_display.h"
#include "panel/surface.h"
#include "panel/transfers.h"
#include "panel/wire.h"

namespace nightcap::webview {

class PanelDisplay::Server {
public:
    Server(PanelSize size, std::string keymap, Host host, UniqueFd epoll, UniqueFd timer, UniqueFd ours,
           UniqueFd theirs);

    UniqueFd take_client() { return std::move(client_); }
    int wake_fd() const { return epoll_.get(); }
    bool alive() const { return alive_; }
    void dispatch();
    void resize(PanelSize size);
    void set_visible(bool visible);
    void set_focused(bool focused);
    void set_keymap(std::string keymap);
    void motion(double x, double y);
    void leave();
    void button(std::uint32_t button, bool down);
    void scroll(double dx, double dy, bool precise);
    void modifiers(std::uint32_t held, std::uint32_t locked);
    void key(std::uint32_t key, bool down);
    std::optional<graphics::Box> caret() const;
    void compose(std::string_view text, int cursor_begin, int cursor_end);
    void insert(std::string_view text);
    graphics::Damage take_damage() { return std::exchange(damage_, {}); }
    void draw(const PanelTarget& target, graphics::Box box) const;

private:
    using Box = graphics::Box;
    using Surface = panel::Surface;

    enum class Kind : std::uint8_t {
        kDisplay,
        kRegistry,
        kCallback,
        kCompositor,
        kRegion,
        kSurface,
        kShm,
        kPool,
        kBuffer,
        kSeat,
        kPointer,
        kKeyboard,
        kTouch,
        kOutput,
        kDataManager,
        kDataDevice,
        kDataSource,
        kDataOffer,
        kWmBase,
        kPositioner,
        kXdgSurface,
        kToplevel,
        kPopup,
        kViewporter,
        kViewport,
        kFractionalManager,
        kFractionalScale,
        kCursorManager,
        kCursorDevice,
        kTextInputManager,
        kTextInput,
    };
    // `link` is the surface a role, viewport or scale object belongs to.
    struct Object {
        Kind kind;
        std::uint32_t version = 1;
        std::uint32_t link = 0;
    };
    struct Global {
        const char* interface;
        std::uint32_t version;
        Kind kind;
    };
    static const Global kGlobals[];
    // zwp_text_input_v3. What the page asks for counts from its next commit.
    struct TextInput {
        struct State {
            bool enabled = false, secret = false;
            graphics::Box caret;
        };
        State now, pending;
        std::uint32_t commits = 0;
    };

    // False when the request is wrong: the client is then cut off.
    bool answer(const panel::Request& request);
    bool answer_display(std::uint16_t opcode, panel::Arguments& in);
    bool answer_registry(std::uint16_t opcode, panel::Arguments& in);
    bool answer_compositor(std::uint16_t opcode, panel::Arguments& in);
    bool answer_region(std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_surface(std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_shm(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_seat(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_data(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_wm_base(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_positioner(std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_xdg_surface(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_role(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_scaling(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_cursor(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    bool answer_text_input(const Object& object, std::uint32_t id, std::uint16_t opcode, panel::Arguments& in);
    void bound(std::uint32_t id, const Object& object);

    bool add(std::uint32_t id, Object object);
    void remove(std::uint32_t id);
    void cut_off(const char* why);
    panel::Wire::Event event(std::uint32_t id, std::uint16_t opcode) { return {wire_, id, opcode}; }
    std::uint32_t next_serial() { return ++serial_; }
    std::uint32_t press_serial(bool down);
    // Only a page the user is in may copy or read the clipboard.
    bool in_use() const { return key_focus_ != 0 && first_press_ != 0; }
    std::uint32_t now_ms() const;
    std::vector<std::uint32_t> all(Kind kind) const;
    Surface* surface(std::uint32_t id);
    const Surface* surface(std::uint32_t id) const;

    void commit(Surface& s);
    void map(Surface& s);
    void unmap(Surface& s);
    void configure(Surface& s);
    void configure_toplevels();
    void place_popup(Surface& s, const panel::Positioner& positioner);
    void close_popups();
    void describe_output(std::uint32_t id, std::uint32_t version);

    // The window's top-left in the panel, in points.
    std::pair<double, double> window_origin(const Surface& s) const;
    std::pair<double, double> surface_origin(const Surface& s) const;
    Box pixels_of(const Surface& s) const;
    Box pixels_of(const Surface& s, Box part, double per_x, double per_y) const;
    // Bottom first: the front page window and the popups over it.
    std::vector<const Surface*> layers() const;

    void answer_frames();
    void follow_pointer();
    void end_pointer_events();
    void follow_focus();
    // The one an input method types into, or null.
    const std::pair<const std::uint32_t, TextInput>* text_field() const;
    bool send_keymap(std::uint32_t keyboard);
    void send_modifiers();
    void offer_clipboard();
    void finish();

    Host host_;
    std::string keymap_;
    PanelSize size_;
    UniqueFd epoll_, timer_, client_;
    panel::Wire wire_;
    panel::Transfers transfers_;
    bool alive_ = true, waiting_to_write_ = false;

    std::unordered_map<std::uint32_t, Object> objects_;
    std::map<std::uint32_t, Surface> surfaces_;
    std::unordered_map<std::uint32_t, panel::Region> regions_;
    std::unordered_map<std::uint32_t, std::shared_ptr<panel::Pool>> pools_;
    std::unordered_map<std::uint32_t, panel::Buffer> buffers_;
    std::unordered_map<std::uint32_t, panel::Positioner> positioners_;
    std::unordered_map<std::uint32_t, std::vector<std::string>> sources_;
    std::unordered_map<std::uint32_t, TextInput> text_inputs_;
    std::vector<std::uint32_t> stack_;  // Mapped windows and popups, oldest first.
    std::uint32_t serial_ = 0, next_offer_ = 0xff000000;

    graphics::Damage damage_;
    bool visible_ = false, focused_ = false;
    std::chrono::steady_clock::time_point last_frames_;

    std::uint32_t pointer_focus_ = 0, key_focus_ = 0;
    bool pointer_inside_ = false;
    double x_ = 0, y_ = 0;
    std::set<std::uint32_t> buttons_, keys_;
    std::uint32_t held_ = 0, locked_ = 0;

    std::uint32_t first_press_ = 0;  // The first key or click since the page last lost the keys.
    std::uint32_t selection_ = 0;    // The page's own copied data.
    std::string copied_;
};

}  // namespace nightcap::webview
