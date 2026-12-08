// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/link.h"

#include <glib-unix.h>
#include <poll.h>

#include <cerrno>
#include <cstdio>

namespace nightcap::webview {

Link::~Link() { remove_watches(); }

void Link::remove_watches() {
    if (input_ != 0) g_source_remove(input_);
    if (output_ != 0) g_source_remove(output_);
    input_ = output_ = 0;
}

bool Link::open(int fd, Dispatch dispatch, Closed closed) {
    fd_ = fd;
    dispatch_ = std::move(dispatch);
    closed_ = std::move(closed);
    input_ = g_unix_fd_add(fd_, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR), on_input, this);
    return input_ != 0;
}

void Link::stop_reading() {
    if (input_ != 0) g_source_remove(input_);
    input_ = 0;
}

gboolean Link::on_input(gint, GIOCondition condition, gpointer data) {
    auto* self = static_cast<Link*>(data);
    for (;;) {
        const Receiver::Received got = self->receiver_.receive(self->fd_);
        switch (got.status) {
        case Receiver::Status::kRecord: {
            Result<Control> control = decode_control(got.bytes);
            if (!control) {
                std::fprintf(stderr, "[webview] rejected malformed control packet: %s\n",
                             control.error().message.c_str());
                continue;
            }
            const bool close = control->op == ControlOp::kClose;
            self->dispatch_(std::move(*control));
            if (close || self->input_ == 0) {
                self->input_ = 0;
                return G_SOURCE_REMOVE;
            }
            continue;
        }
        case Receiver::Status::kTruncated:
            std::fputs("[webview] rejected oversized control packet\n", stderr);
            continue;
        case Receiver::Status::kEmpty:
            if ((condition & (G_IO_HUP | G_IO_ERR)) != 0 && (condition & G_IO_IN) == 0) {
                self->input_ = 0;
                self->closed_("control channel disconnected");
                return G_SOURCE_REMOVE;
            }
            return G_SOURCE_CONTINUE;
        case Receiver::Status::kClosed:
            self->input_ = 0;
            self->closed_("control channel closed");
            return G_SOURCE_REMOVE;
        case Receiver::Status::kFailed:
            self->input_ = 0;
            self->closed_("control channel failed");
            return G_SOURCE_REMOVE;
        }
    }
}

gboolean Link::on_output(gint, GIOCondition condition, gpointer data) {
    auto* self = static_cast<Link*>(data);
    const SendQueue::Flush flushed = self->queue_.flush(self->fd_);
    if (flushed == SendQueue::Flush::kBlocked && (condition & (G_IO_HUP | G_IO_ERR)) == 0) return G_SOURCE_CONTINUE;
    self->output_ = 0;
    if (flushed != SendQueue::Flush::kDrained) {
        self->queue_.clear();
        self->closed_(flushed == SendQueue::Flush::kFailed ? "hybrid channel write failed"
                                                           : "hybrid channel disconnected");
    }
    return G_SOURCE_REMOVE;
}

bool Link::queue(const Event& event) {
    std::optional<std::string> record = encode_event(event);
    if (!record || fd_ < 0) return false;
    if (!queue_.push(std::move(*record))) return false;
    const SendQueue::Flush flushed = queue_.flush(fd_);
    if (flushed == SendQueue::Flush::kFailed) {
        queue_.clear();
        closed_("hybrid channel write failed");
        return false;
    }
    if (flushed == SendQueue::Flush::kBlocked && output_ == 0) {
        output_ = g_unix_fd_add(fd_, static_cast<GIOCondition>(G_IO_OUT | G_IO_HUP | G_IO_ERR), on_output, this);
    }
    return true;
}

void Link::flush_before_exit(std::chrono::milliseconds limit) {
    remove_watches();
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (fd_ >= 0 && !queue_.empty()) {
        if (queue_.flush(fd_) != SendQueue::Flush::kBlocked) break;
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) break;
        pollfd entry{fd_, POLLOUT, 0};
        if (::poll(&entry, 1, static_cast<int>(left.count())) < 0 && errno != EINTR) break;
    }
    queue_.clear();
}

}
