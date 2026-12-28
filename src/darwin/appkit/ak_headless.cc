// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

#include "nightcap/darwin/appkit.h"

namespace nightcap::darwin {

namespace appkit {

struct HeadlessBackend::Impl {
    struct Win {
        int x = 0, y = 0, w = 0, h = 0;
        bool visible = false;
        bool maximized = false;
        WindowSpec spec;
        Looks looks{};
    };
    std::mutex lock;
    std::map<int, Win> windows;
    std::deque<RawEvent> queue;
    TextInputState text;
    int next = 1;
};

HeadlessBackend::HeadlessBackend() : impl_(std::make_unique<Impl>()) {}
HeadlessBackend::~HeadlessBackend() = default;

int HeadlessBackend::create_window(const WindowSpec& spec) {
    const std::lock_guard guard(impl_->lock);
    const int id = impl_->next++;
    impl_->windows[id] = {.x = spec.x, .y = spec.y, .w = spec.width, .h = spec.height, .spec = spec};
    return id;
}
void HeadlessBackend::destroy_window(int window) {
    const std::lock_guard guard(impl_->lock);
    impl_->windows.erase(window);
}
void HeadlessBackend::set_title(int, const std::string&) {}
void HeadlessBackend::set_frame(int window, int x, int y, int width, int height) {
    const std::lock_guard guard(impl_->lock);
    if (auto it = impl_->windows.find(window); it != impl_->windows.end()) {
        it->second.x = x, it->second.y = y, it->second.w = width, it->second.h = height;
    }
}
void HeadlessBackend::set_maximized(int window, bool on) {
    const std::lock_guard guard(impl_->lock);
    if (auto it = impl_->windows.find(window); it != impl_->windows.end()) it->second.maximized = on;
}
bool HeadlessBackend::maximized(int window) {
    const std::lock_guard guard(impl_->lock);
    const auto it = impl_->windows.find(window);
    return it != impl_->windows.end() && it->second.maximized;
}
void HeadlessBackend::set_title_bar(int window, std::optional<std::uint32_t> rgb) {
    const std::lock_guard guard(impl_->lock);
    if (auto it = impl_->windows.find(window); it != impl_->windows.end()) it->second.looks.title_bar = rgb;
}
void HeadlessBackend::set_shadow(int window, bool on) {
    const std::lock_guard guard(impl_->lock);
    if (auto it = impl_->windows.find(window); it != impl_->windows.end()) it->second.looks.shadow = on;
}
void HeadlessBackend::set_opacity(int window, double opacity) {
    const std::lock_guard guard(impl_->lock);
    if (auto it = impl_->windows.find(window); it != impl_->windows.end()) it->second.looks.opacity = opacity;
}
void HeadlessBackend::set_size_limits(int window, const SizeLimits& limits) {
    const std::lock_guard guard(impl_->lock);
    if (auto it = impl_->windows.find(window); it != impl_->windows.end()) it->second.looks.limits = limits;
}
void HeadlessBackend::set_owner(int window, int owner) {
    const std::lock_guard guard(impl_->lock);
    if (auto it = impl_->windows.find(window); it != impl_->windows.end()) it->second.looks.owner = owner;
}
HeadlessBackend::Looks HeadlessBackend::looks(int window) const {
    const std::lock_guard guard(impl_->lock);
    const auto it = impl_->windows.find(window);
    return it != impl_->windows.end() ? it->second.looks : Looks{};
}
void HeadlessBackend::get_frame(int window, int& x, int& y, int& width, int& height) {
    const std::lock_guard guard(impl_->lock);
    const auto it = impl_->windows.find(window);
    const Impl::Win win = it != impl_->windows.end() ? it->second : Impl::Win{};
    x = win.x;
    y = win.y;
    width = win.w;
    height = win.h;
}
void HeadlessBackend::show(int window, bool visible) {
    const std::lock_guard guard(impl_->lock);
    if (auto it = impl_->windows.find(window); it != impl_->windows.end()) it->second.visible = visible;
}
void HeadlessBackend::raise(int) {}
void HeadlessBackend::minimize(int) {}
void HeadlessBackend::restore(int) {}
void HeadlessBackend::set_fullscreen(int, bool) {}
void HeadlessBackend::mouse_position(double& x, double& y) { x = mouse_x_, y = mouse_y_; }

void HeadlessBackend::poll(int timeout_ms, std::vector<RawEvent>& out) {
    {
        const std::lock_guard guard(impl_->lock);
        if (!impl_->queue.empty()) {
            out.insert(out.end(), impl_->queue.begin(), impl_->queue.end());
            impl_->queue.clear();
            return;
        }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(std::min(timeout_ms, 2)));
}
void HeadlessBackend::wake() {}
void HeadlessBackend::start_text_input(int window, const TextInputRect& caret) {
    const std::lock_guard guard(impl_->lock);
    TextInputState& text = impl_->text;
    if (!text.active || text.window != window) ++text.starts;
    text.window = window;
    text.active = true;
    text.caret = caret;
}
void HeadlessBackend::stop_text_input(int window) {
    const std::lock_guard guard(impl_->lock);
    TextInputState& text = impl_->text;
    if (!text.active || text.window != window) return;
    text.active = false;
    ++text.stops;
}
HeadlessBackend::TextInputState HeadlessBackend::text_input() const {
    const std::lock_guard guard(impl_->lock);
    return impl_->text;
}
std::optional<WindowSpec> HeadlessBackend::opened(int window) const {
    const std::lock_guard guard(impl_->lock);
    const auto it = impl_->windows.find(window);
    return it != impl_->windows.end() ? std::optional(it->second.spec) : std::nullopt;
}
bool HeadlessBackend::shown(int window) const {
    const std::lock_guard guard(impl_->lock);
    const auto it = impl_->windows.find(window);
    return it != impl_->windows.end() && it->second.visible;
}
void HeadlessBackend::inject(RawEvent event) {
    const std::lock_guard guard(impl_->lock);
    impl_->queue.push_back(std::move(event));
}

}  // namespace appkit

namespace {
std::unique_ptr<appkit::Backend>& backend_slot() {
    static std::unique_ptr<appkit::Backend> backend;
    return backend;
}
}  // namespace

std::unique_ptr<appkit::Backend> set_appkit_backend(std::unique_ptr<appkit::Backend> backend) {
    return std::exchange(backend_slot(), std::move(backend));
}

appkit::Backend& appkit_backend() {
    auto& slot = backend_slot();
    if (!slot) slot = std::make_unique<appkit::HeadlessBackend>();
    return *slot;
}

}  // namespace nightcap::darwin
