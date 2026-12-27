// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/webview/panel_display.h"

#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "nightcap/webview/panel_keys.h"
#include "panel/server.h"

namespace nightcap::webview {
namespace {

using panel::Role;

constexpr std::chrono::milliseconds kFrame{16};
// What a wheel notch scrolls, as libinput reports it.
constexpr double kNotch = 15;

bool watch(int epoll, int fd) {
    epoll_event event{};
    event.events = EPOLLIN;
    event.data.fd = fd;
    return fd >= 0 && ::epoll_ctl(epoll, EPOLL_CTL_ADD, fd, &event) == 0;
}

// The protocol keeps a message under 4000 bytes, and a string on the wire ends at its first NUL.
std::string_view sendable(std::string_view text) {
    constexpr std::size_t kMost = 4000;
    text = text.substr(0, text.find('\0'));
    if (text.size() <= kMost) return text;
    std::size_t end = kMost;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    return text.substr(0, end);
}

PanelSize usable(PanelSize size) {
    return {std::clamp(size.width, 1, 8192), std::clamp(size.height, 1, 8192), std::clamp(size.scale, 0.5, 4.0)};
}

}  // namespace

PanelDisplay::PanelDisplay(std::unique_ptr<Server> server) : server_(std::move(server)) {}
PanelDisplay::~PanelDisplay() = default;

Result<std::unique_ptr<PanelDisplay>> PanelDisplay::open(PanelSize size, std::string keymap, Host host) {
    int ends[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) return fail("cannot open a panel's display");
    UniqueFd ours(ends[0]), theirs(ends[1]);
    UniqueFd epoll(::epoll_create1(EPOLL_CLOEXEC));
    UniqueFd timer(::timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK));
    if (epoll.get() < 0 || !watch(epoll.get(), ours.get()) || !watch(epoll.get(), timer.get()))
        return fail("cannot watch a panel's display");
    return std::unique_ptr<PanelDisplay>(
        new PanelDisplay(std::make_unique<Server>(usable(size), std::move(keymap), std::move(host), std::move(epoll),
                                                  std::move(timer), std::move(ours), std::move(theirs))));
}

UniqueFd PanelDisplay::take_client() { return server_->take_client(); }
int PanelDisplay::wake_fd() const { return server_->wake_fd(); }
void PanelDisplay::dispatch() { server_->dispatch(); }
bool PanelDisplay::alive() const { return server_->alive(); }
void PanelDisplay::resize(PanelSize size) { server_->resize(usable(size)); }
void PanelDisplay::set_visible(bool visible) { server_->set_visible(visible); }
void PanelDisplay::set_focused(bool focused) { server_->set_focused(focused); }
void PanelDisplay::set_keymap(std::string keymap) { server_->set_keymap(std::move(keymap)); }
void PanelDisplay::motion(double x, double y) { server_->motion(x, y); }
void PanelDisplay::leave() { server_->leave(); }
void PanelDisplay::button(std::uint32_t button, bool down) { server_->button(button, down); }
void PanelDisplay::scroll(double dx, double dy, bool precise) { server_->scroll(dx, dy, precise); }
void PanelDisplay::modifiers(std::uint32_t held, std::uint32_t locked) { server_->modifiers(held, locked); }
void PanelDisplay::key(std::uint32_t key, bool down) { server_->key(key, down); }
std::optional<graphics::Box> PanelDisplay::caret() const { return server_->caret(); }
void PanelDisplay::compose(std::string_view text, int cursor_begin, int cursor_end) {
    server_->compose(text, cursor_begin, cursor_end);
}
void PanelDisplay::insert(std::string_view text) { server_->insert(text); }
graphics::Damage PanelDisplay::take_damage() { return server_->take_damage(); }
void PanelDisplay::draw(const PanelTarget& target, graphics::Box box) const { server_->draw(target, box); }

PanelDisplay::Server::Server(PanelSize size, std::string keymap, Host host, UniqueFd epoll, UniqueFd timer,
                             UniqueFd ours, UniqueFd theirs)
    : host_(std::move(host)),
      keymap_(std::move(keymap)),
      size_(size),
      epoll_(std::move(epoll)),
      timer_(std::move(timer)),
      client_(std::move(theirs)),
      wire_(std::move(ours)),
      transfers_(epoll_.get()) {
    objects_.emplace(1, Object{Kind::kDisplay});
}

std::uint32_t PanelDisplay::Server::now_ms() const {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

void PanelDisplay::Server::cut_off(const char* why) {
    if (!alive_) return;
    alive_ = false;
    std::fprintf(stderr, "[webview] a page in a panel was cut off: %s\n", why);
    (void)::epoll_ctl(epoll_.get(), EPOLL_CTL_DEL, wire_.fd(), nullptr);
    wire_ = panel::Wire(UniqueFd());
}

void PanelDisplay::Server::dispatch() {
    std::array<epoll_event, 8> events{};
    const int count = ::epoll_wait(epoll_.get(), events.data(), static_cast<int>(events.size()), 0);
    for (int i = 0; i < count; ++i) {
        const int fd = events[static_cast<std::size_t>(i)].data.fd;
        if (fd == timer_.get()) {
            std::uint64_t expired = 0;
            (void)!::read(fd, &expired, sizeof expired);
        } else if (alive_ && fd == wire_.fd()) {
            const bool open = wire_.Receive();
            while (alive_) {
                const std::optional<panel::Request> request = wire_.Next();
                if (!request) break;
                if (!answer(*request)) cut_off("it sent a request this display does not take");
            }
            if (!open && alive_) {
                alive_ = false;
                (void)::epoll_ctl(epoll_.get(), EPOLL_CTL_DEL, fd, nullptr);
            }
        } else {
            transfers_.ready(fd);
        }
    }
    answer_frames();
    finish();
    if (!damage_.empty() && host_.changed) host_.changed();
}

// Every entry point ends here: what it queued goes out now, or once the socket has room.
void PanelDisplay::Server::finish() {
    if (!alive_) return;
    if (!wire_.Flush()) return cut_off("it stopped reading");
    if (wire_.blocked() == waiting_to_write_) return;
    waiting_to_write_ = wire_.blocked();
    epoll_event event{};
    event.events = EPOLLIN | (waiting_to_write_ ? EPOLLOUT : 0u);
    event.data.fd = wire_.fd();
    (void)::epoll_ctl(epoll_.get(), EPOLL_CTL_MOD, wire_.fd(), &event);
}

// ---- Size, sight and pacing.

void PanelDisplay::Server::resize(PanelSize size) {
    if (size == size_) return;
    const bool scaled = size.scale != size_.scale;
    size_ = size;
    if (scaled) {
        for (const std::uint32_t id : all(Kind::kFractionalScale))
            event(id, 0).u32(static_cast<std::uint32_t>(std::lround(size_.scale * 120)));
    }
    for (const std::uint32_t id : all(Kind::kOutput)) describe_output(id, objects_.at(id).version);
    configure_toplevels();
    finish();
}

void PanelDisplay::Server::set_visible(bool visible) {
    if (std::exchange(visible_, visible) == visible) return;
    configure_toplevels();
    follow_focus();
    if (visible_) {
        answer_frames();
    } else {
        leave();
    }
    finish();
}

void PanelDisplay::Server::answer_frames() {
    if (!visible_ || !alive_) return;
    const bool waiting = std::ranges::any_of(surfaces_, [](const auto& entry) { return !entry.second.frames.empty(); });
    if (!waiting) return;
    const auto now = std::chrono::steady_clock::now();
    if (const auto passed = now - last_frames_; passed < kFrame) {
        itimerspec when{};
        when.it_value.tv_nsec = std::chrono::nanoseconds(kFrame - passed).count();
        (void)::timerfd_settime(timer_.get(), 0, &when, nullptr);
        return;
    }
    last_frames_ = now;
    for (auto& [id, s] : surfaces_) {
        for (const std::uint32_t callback : std::exchange(s.frames, {})) {
            event(callback, 0).u32(now_ms());
            remove(callback);
        }
    }
}

// ---- The picture.

std::pair<double, double> PanelDisplay::Server::window_origin(const Surface& s) const {
    double x = 0, y = 0;
    const Surface* at = &s;
    // A chain longer than this is a loop.
    for (int depth = 0; depth < 16 && at != nullptr && at->role == Role::kPopup; ++depth) {
        x += at->place.x0, y += at->place.y0;
        at = surface(at->parent);
    }
    return {x, y};
}
std::pair<double, double> PanelDisplay::Server::surface_origin(const Surface& s) const {
    const auto [x, y] = window_origin(s);
    return {x - s.geometry.x0, y - s.geometry.y0};
}

graphics::Box PanelDisplay::Server::pixels_of(const Surface& s) const {
    const auto [x, y] = surface_origin(s);
    const int left = static_cast<int>(std::lround(x * size_.scale));
    const int top = static_cast<int>(std::lround(y * size_.scale));
    return {
        left, top, left + static_cast<int>(std::lround(s.width() * size_.scale)),
        top + static_cast<int>(std::lround(s.height() * size_.scale))};
}
graphics::Box PanelDisplay::Server::pixels_of(const Surface& s, Box part, double per_x, double per_y) const {
    const Box all = pixels_of(s);
    return {
        all.x0 + std::max(static_cast<int>(std::floor(part.x0 * per_x)), 0),
        all.y0 + std::max(static_cast<int>(std::floor(part.y0 * per_y)), 0),
        std::min(all.x0 + static_cast<int>(std::ceil(part.x1 * per_x)), all.x1),
        std::min(all.y0 + static_cast<int>(std::ceil(part.y1 * per_y)), all.y1)};
}

std::vector<const panel::Surface*> PanelDisplay::Server::layers() const {
    std::vector<const Surface*> out(1, nullptr);
    for (const std::uint32_t id : stack_) {
        const Surface* s = surface(id);
        if (s->role == Role::kToplevel) {
            out.front() = s;
        } else {
            out.push_back(s);
        }
    }
    if (out.front() == nullptr) out.clear();
    return out;
}

void PanelDisplay::Server::draw(const PanelTarget& target, graphics::Box box) const {
    const int width = static_cast<int>(std::lround(size_.width * size_.scale));
    const int height = static_cast<int>(std::lround(size_.height * size_.scale));
    const Box clip{
        std::max({box.x0, 0, -target.x}) + target.x, std::max({box.y0, 0, -target.y}) + target.y,
        std::min({box.x1 + target.x, width + target.x, target.width}),
        std::min({box.y1 + target.y, height + target.y, target.height})};
    if (clip.empty()) return;
    for (const Surface* s : layers()) {
        Box place = pixels_of(*s);
        place = {place.x0 + target.x, place.y0 + target.y, place.x1 + target.x, place.y1 + target.y};
        panel::draw_picture(s->picture, place, target.pixels, target.width, clip);
    }
}

// ---- Input.

void PanelDisplay::Server::end_pointer_events() {
    for (const std::uint32_t id : all(Kind::kPointer)) {
        if (objects_.at(id).version >= 5) event(id, 5);
    }
}

// A held button keeps the pointer on the surface it was pressed on.
void PanelDisplay::Server::follow_pointer() {
    std::uint32_t under = 0;
    if (pointer_inside_) {
        for (const Surface* s : layers()) {
            const auto [left, top] = surface_origin(*s);
            const double x = x_ - left, y = y_ - top;
            const bool inside = x >= 0 && y >= 0 && x < s->width() && y < s->height();
            if (inside && (!s->input || s->input->contains(x, y))) under = s->id;
        }
    }
    const Surface* const held = surface(pointer_focus_);
    if (!buttons_.empty() && held != nullptr && held->mapped) under = pointer_focus_;
    if (under == pointer_focus_) return;
    const std::vector<std::uint32_t> pointers = all(Kind::kPointer);
    if (surface(pointer_focus_) != nullptr) {
        for (const std::uint32_t id : pointers) event(id, 1).u32(next_serial()).u32(pointer_focus_);
        end_pointer_events();
    }
    pointer_focus_ = under;
    const Surface* s = surface(under);
    if (s == nullptr) return;
    const auto [left, top] = surface_origin(*s);
    for (const std::uint32_t id : pointers) event(id, 0).u32(next_serial()).u32(under).fixed(x_ - left).fixed(y_ - top);
    end_pointer_events();
}

void PanelDisplay::Server::motion(double x, double y) {
    pointer_inside_ = true;
    x_ = x, y_ = y;
    const std::uint32_t before = pointer_focus_;
    follow_pointer();
    if (const Surface* s = surface(pointer_focus_); s != nullptr && before == pointer_focus_) {
        const auto [left, top] = surface_origin(*s);
        for (const std::uint32_t id : all(Kind::kPointer)) event(id, 2).u32(now_ms()).fixed(x_ - left).fixed(y_ - top);
        end_pointer_events();
    }
    finish();
}

void PanelDisplay::Server::leave() {
    pointer_inside_ = false;
    follow_pointer();
    finish();
}

std::uint32_t PanelDisplay::Server::press_serial(bool down) {
    const std::uint32_t serial = next_serial();
    if (down && first_press_ == 0) first_press_ = serial;
    return serial;
}

void PanelDisplay::Server::button(std::uint32_t button, bool down) {
    if (down ? !buttons_.insert(button).second : buttons_.erase(button) == 0) return;
    if (surface(pointer_focus_) != nullptr) {
        for (const std::uint32_t id : all(Kind::kPointer))
            event(id, 3).u32(press_serial(down)).u32(now_ms()).u32(button).u32(down ? 1 : 0);
        end_pointer_events();
    }
    follow_pointer();
    finish();
}

void PanelDisplay::Server::scroll(double dx, double dy, bool precise) {
    if (surface(pointer_focus_) == nullptr || (dx == 0 && dy == 0)) return;
    for (const std::uint32_t id : all(Kind::kPointer)) {
        const std::uint32_t version = objects_.at(id).version;
        if (version >= 5) event(id, 6).u32(precise ? 2 : 0);
        for (const auto& [axis, amount] : {std::pair{0u, dy}, std::pair{1u, dx}}) {
            if (amount == 0) continue;
            if (!precise && version >= 8) event(id, 9).u32(axis).i32(static_cast<std::int32_t>(amount * 120));
            event(id, 4).u32(now_ms()).u32(axis).fixed(precise ? amount : amount * kNotch);
        }
    }
    end_pointer_events();
    finish();
}

void PanelDisplay::Server::send_modifiers() {
    if (key_focus_ == 0) return;
    for (const std::uint32_t id : all(Kind::kKeyboard))
        event(id, 4).u32(next_serial()).u32(held_).u32(0).u32(locked_).u32(0);
}

void PanelDisplay::Server::set_keymap(std::string keymap) {
    if (keymap == keymap_) return;
    keymap_ = std::move(keymap);
    for (const std::uint32_t id : all(Kind::kKeyboard)) (void)send_keymap(id);
    // A client starts a new keymap with nothing held.
    send_modifiers();
    finish();
}

void PanelDisplay::Server::modifiers(std::uint32_t held, std::uint32_t locked) {
    if (held == held_ && locked == locked_) return;
    held_ = held, locked_ = locked;
    send_modifiers();
    finish();
}

void PanelDisplay::Server::key(std::uint32_t key, bool down) {
    if (key_focus_ == 0 || (down ? !keys_.insert(key).second : keys_.erase(key) == 0)) return;
    for (const std::uint32_t id : all(Kind::kKeyboard))
        event(id, 3).u32(press_serial(down)).u32(now_ms()).u32(key).u32(down ? 1 : 0);
    finish();
}

const std::pair<const std::uint32_t, PanelDisplay::Server::TextInput>* PanelDisplay::Server::text_field() const {
    if (key_focus_ == 0) return nullptr;
    const auto found = std::ranges::find_if(
        text_inputs_, [](const auto& entry) { return entry.second.now.enabled && !entry.second.now.secret; });
    return found != text_inputs_.end() ? &*found : nullptr;
}

std::optional<graphics::Box> PanelDisplay::Server::caret() const {
    const auto* const field = text_field();
    const Surface* const s = surface(key_focus_);
    if (field == nullptr || s == nullptr) return std::nullopt;
    const auto [x, y] = surface_origin(*s);
    const int left = static_cast<int>(x), top = static_cast<int>(y);
    const Box& at = field->second.now.caret;
    return Box{at.x0 + left, at.y0 + top, std::max(at.x1, at.x0 + 1) + left, std::max(at.y1, at.y0 + 1) + top};
}

void PanelDisplay::Server::compose(std::string_view text, int cursor_begin, int cursor_end) {
    const auto* const field = text_field();
    if (field == nullptr) return;
    text = sendable(text);
    const int size = static_cast<int>(text.size());
    event(field->first, 2).string(text).i32(std::clamp(cursor_begin, 0, size)).i32(std::clamp(cursor_end, 0, size));
    event(field->first, 5).u32(field->second.commits);
    finish();
}

// Without a composition in the same step, the page drops the one it shows.
void PanelDisplay::Server::insert(std::string_view text) {
    const auto* const field = text_field();
    if (field == nullptr) return;
    text = text.substr(0, text.find('\0'));
    do {
        const std::string_view piece = sendable(text);
        event(field->first, 3).string(piece);
        event(field->first, 5).u32(field->second.commits);
        // Bytes that aren't text can't be split.
        if (piece.empty()) break;
        text.remove_prefix(piece.size());
    } while (!text.empty());
    finish();
}

void PanelDisplay::Server::set_focused(bool focused) {
    if (std::exchange(focused_, focused) == focused) return;
    if (!focused_) close_popups();
    configure_toplevels();
    follow_focus();
    finish();
}

// Keys go to the front page window, or to a menu that asked for them.
void PanelDisplay::Server::follow_focus() {
    std::uint32_t wanted = 0;
    if (focused_ && visible_) {
        for (const Surface* s : layers()) {
            if (s->role == Role::kToplevel || s->grabs) wanted = s->id;
        }
    }
    if (wanted == key_focus_) return;
    const std::vector<std::uint32_t> keyboards = all(Kind::kKeyboard);
    if (surface(key_focus_) != nullptr) {
        for (const std::uint32_t id : keyboards) event(id, 2).u32(next_serial()).u32(key_focus_);
        for (auto& [id, input] : text_inputs_) {
            event(id, 1).u32(key_focus_);
            input.now = input.pending = {};
        }
    }
    const bool arrived = key_focus_ == 0;
    key_focus_ = wanted;
    keys_.clear();
    if (wanted == 0) {
        first_press_ = 0;
        return;
    }
    if (arrived) offer_clipboard();
    for (const std::uint32_t id : keyboards) event(id, 1).u32(next_serial()).u32(wanted).array({});
    for (const auto& [id, input] : text_inputs_) event(id, 0).u32(wanted);
    send_modifiers();
}

}  // namespace nightcap::webview
