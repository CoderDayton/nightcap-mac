// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <glib.h>

#include <chrono>
#include <functional>
#include <string>

#include "channel.h"
#include "nightcap/webview/protocol.h"

namespace nightcap::webview {

class Link {
public:
    using Dispatch = std::function<void(Control)>;
    using Closed = std::function<void(const char* reason)>;

    Link() = default;
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;
    ~Link();

    bool open(int fd, Dispatch dispatch, Closed closed);
    bool queue(const Event& event);
    void stop_reading();
    void flush_before_exit(std::chrono::milliseconds limit);

private:
    static gboolean on_input(gint fd, GIOCondition condition, gpointer self);
    static gboolean on_output(gint fd, GIOCondition condition, gpointer self);
    void remove_watches();

    int fd_ = -1;
    guint input_ = 0;
    guint output_ = 0;
    Dispatch dispatch_;
    Closed closed_;
    SendQueue queue_{64, 1u << 20};
    Receiver receiver_;
};

}
