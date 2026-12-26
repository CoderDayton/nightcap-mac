// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "window/mouse_grab.h"

namespace nightcap::window::testing {

class FakeMouse final : public MouseDevice {
public:
    bool Apply(const MouseOrder& order) override {
        orders.push_back(order);
        return !fail;
    }
    MouseSense Sense() override { return MouseSense{pointer, size}; }
    bool Hold(WindowPoint) override { return !hold_fails; }
    bool Landing() const override { return landing; }

    const MouseOrder& last() const { return orders.back(); }

    std::vector<MouseOrder> orders;
    std::optional<WindowPoint> pointer = WindowPoint{300, 200};
    WindowSize size{800, 600};
    bool fail = false;
    bool hold_fails = false;
    bool landing = false;
};

struct FakeClock {
    std::uint64_t frames = 0;
    std::uint64_t ms = 1000;

    GrabClock Make() {
        return GrabClock{[this] { return frames; }, [this] { return ms; }};
    }
};

struct FakeClient {
    MouseLock lock;
    bool answers = true;
    int queries = 0;

    static bool Query(void* context, MouseLock* out) {
        auto* self = static_cast<FakeClient*>(context);
        ++self->queries;
        if (!self->answers) return false;
        *out = self->lock;
        return true;
    }
};

struct MouseRig {
    explicit MouseRig(bool wayland = false) : grab(mouse, clock.Make(), GrabOptions{wayland}) {
        grab.AttachLockQuery(&FakeClient::Query, &client);
    }

    bool grabbed() const { return grab.shown().grabbed; }
    bool centered() const { return grab.shown().centered; }
    CursorShape cursor() const { return grab.shown().cursor; }

    FakeMouse mouse;
    FakeClock clock;
    FakeClient client;
    MouseGrab grab;
};

inline CursorImagePtr Picture(std::uint8_t shade) {
    auto image = std::make_shared<CursorImage>();
    image->width = 2;
    image->height = 2;
    image->rgba.assign(16, shade);
    return image;
}

}
