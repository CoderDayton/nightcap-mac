// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gtest/gtest.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "nightcap/graphics/damage.h"
#include "panel/wire.h"

namespace nightcap::webview {

// A page's side of a panel's display, spoken by hand: requests and events have the same form, so Wire serves both ends.
class PanelClient {
public:
    using Box = graphics::Box;
    using Request = panel::Request;
    using Wire = panel::Wire;

    virtual ~PanelClient() = default;

protected:
    // Lets the display answer what was sent.
    virtual void serve() = 0;

    void connect(UniqueFd connection) {
        wire_.emplace(std::move(connection));
        next_ = 2;
        send(1, 1).u32(registry_ = take());
        globals_.clear();
        for (const Request& event : exchange()) {
            if (event.object != registry_) continue;
            panel::Arguments in(event.arguments, wire_->fds());
            const std::uint32_t name = in.u32();
            const std::string interface = in.string();
            globals_[interface] = {name, in.u32()};
        }
        compositor_ = bind("wl_compositor");
        shm_ = bind("wl_shm");
        output_ = bind("wl_output");
        seat_ = bind("wl_seat");
        wm_ = bind("xdg_wm_base");
        send(seat_, 0).u32(pointer_ = take());
        send(seat_, 1).u32(keyboard_ = take());
        exchange();
    }

    std::uint32_t take() { return next_++; }
    Wire::Event send(std::uint32_t object, std::uint16_t opcode) { return {*wire_, object, opcode}; }
    std::uint32_t bind(const std::string& interface) {
        const auto [name, version] = globals_.at(interface);
        const std::uint32_t id = take();
        send(registry_, 0).u32(name).string(interface).u32(version).u32(id);
        return id;
    }

    std::vector<Request> exchange() {
        EXPECT_TRUE(wire_->Flush());
        serve();
        wire_->Receive();
        std::vector<Request> out;
        while (std::optional<Request> event = wire_->Next()) out.push_back(std::move(*event));
        return out;
    }
    static std::vector<std::uint32_t> words(const Request& event) {
        std::vector<std::uint32_t> out(event.arguments.size() / 4);
        std::copy_n(event.arguments.data(), out.size() * 4, reinterpret_cast<char*>(out.data()));
        return out;
    }
    static const Request* find(const std::vector<Request>& events, std::uint32_t object, std::uint16_t opcode) {
        const auto found = std::ranges::find_if(
            events, [&](const Request& event) { return event.object == object && event.opcode == opcode; });
        return found != events.end() ? &*found : nullptr;
    }

    std::uint32_t buffer(int width, int height, std::uint32_t color, bool cut_short = false) {
        const int size = width * height * 4;
        UniqueFd fd(::memfd_create("panel-test", MFD_CLOEXEC));
        const std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width * height), color);
        EXPECT_EQ(::write(fd.get(), pixels.data(), static_cast<std::size_t>(size)), size);
        if (cut_short) {
            EXPECT_EQ(::ftruncate(fd.get(), 16), 0);
        }
        const std::uint32_t pool = take(), id = take();
        send(shm_, 0).u32(pool).fd(std::move(fd)).i32(size);
        send(pool, 0).u32(id).i32(0).i32(width).i32(height).i32(width * 4).u32(0);
        send(pool, 1);
        return id;
    }
    void paint(std::uint32_t surface, int width, int height, std::uint32_t color) {
        const std::uint32_t painted = buffer(width, height, color);
        send(surface, 1).u32(painted).i32(0).i32(0);
        send(surface, 9).i32(0).i32(0).i32(width).i32(height);
        send(surface, 6);
    }
    void acknowledge(const std::vector<Request>& events, std::uint32_t xdg) {
        const Request* configure = find(events, xdg, 0);
        ASSERT_NE(configure, nullptr);
        send(xdg, 4).u32(words(*configure).at(0));
    }

    struct Window {
        std::uint32_t surface, xdg, role;
    };
    Window window() {
        const Window w{take(), take(), take()};
        send(compositor_, 0).u32(w.surface);
        send(wm_, 2).u32(w.xdg).u32(w.surface);
        send(w.xdg, 1).u32(w.role);
        send(w.surface, 6);
        configured_ = exchange();
        acknowledge(configured_, w.xdg);
        return w;
    }
    Window popup(const Window& parent, Box anchor, int width, int height) {
        const std::uint32_t positioner = take();
        const Window w{take(), take(), take()};
        send(wm_, 1).u32(positioner);
        send(positioner, 1).i32(width).i32(height);
        send(positioner, 2).i32(anchor.x0).i32(anchor.y0).i32(anchor.x1 - anchor.x0).i32(anchor.y1 - anchor.y0);
        send(positioner, 3).u32(6);
        send(positioner, 4).u32(8);
        send(positioner, 5).u32(1 | 8);
        send(compositor_, 0).u32(w.surface);
        send(wm_, 2).u32(w.xdg).u32(w.surface);
        send(w.xdg, 2).u32(w.role).u32(parent.xdg).u32(positioner);
        send(w.role, 1).u32(seat_).u32(1);
        send(w.surface, 6);
        configured_ = exchange();
        acknowledge(configured_, w.xdg);
        return w;
    }

    std::optional<Wire> wire_;
    std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> globals_;
    std::vector<Request> configured_;
    std::uint32_t next_ = 2, registry_ = 0, compositor_ = 0, shm_ = 0, output_ = 0, seat_ = 0, wm_ = 0;
    std::uint32_t pointer_ = 0, keyboard_ = 0;
};

}  // namespace nightcap::webview
