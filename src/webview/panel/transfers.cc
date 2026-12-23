// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "panel/transfers.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/epoll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <utility>

namespace nightcap::webview::panel {
namespace {

constexpr std::size_t kMostText = std::size_t{16} << 20;
constexpr std::size_t kMostTransfers = 16;

// A pipe has no MSG_NOSIGNAL, and SIGPIPE would end the app when a page stops reading.
ssize_t write_quietly(int fd, const std::string& text) {
    sigset_t pipe, before, pending;
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    sigpending(&pending);
    const bool was_pending = sigismember(&pending, SIGPIPE) == 1;
    ::pthread_sigmask(SIG_BLOCK, &pipe, &before);
    const ssize_t wrote = ::write(fd, text.data(), text.size());
    const int error = errno;
    if (wrote < 0 && error == EPIPE && !was_pending) {
        const timespec now{};
        while (::sigtimedwait(&pipe, nullptr, &now) < 0 && errno == EINTR) {
        }
    }
    ::pthread_sigmask(SIG_SETMASK, &before, nullptr);
    errno = error;
    return wrote;
}

bool again(int error) { return error == EINTR || error == EAGAIN || error == EWOULDBLOCK; }

}  // namespace

void Transfers::start(Transfer transfer, std::uint32_t events) {
    const int fd = transfer.pipe.get();
    if (fd < 0 || transfers_.size() >= kMostTransfers) return;
    const int flags = ::fcntl(fd, F_GETFL);
    epoll_event event{};
    event.events = events;
    event.data.fd = fd;
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0 ||
        ::epoll_ctl(epoll_, EPOLL_CTL_ADD, fd, &event) != 0)
        return;
    transfers_.insert_or_assign(fd, std::move(transfer));
}

void Transfers::send(UniqueFd pipe, std::string text) {
    if (!text.empty()) start({std::move(pipe), std::move(text), nullptr}, EPOLLOUT);
}
void Transfers::receive(UniqueFd pipe, Received done) { start({std::move(pipe), {}, std::move(done)}, EPOLLIN); }

bool Transfers::ready(int fd) {
    const auto found = transfers_.find(fd);
    if (found == transfers_.end()) return false;
    Transfer& t = found->second;
    bool over = false;
    if (t.done) {
        char bytes[16384];
        const ssize_t got = ::read(fd, bytes, sizeof bytes);
        if (got > 0) t.text.append(bytes, static_cast<std::size_t>(got));
        over = got == 0 || (got < 0 && !again(errno)) || t.text.size() > kMostText;
        if (got != 0 && over) t.done = nullptr;
    } else {
        const ssize_t wrote = write_quietly(fd, t.text);
        if (wrote > 0) t.text.erase(0, static_cast<std::size_t>(wrote));
        over = t.text.empty() || (wrote < 0 && !again(errno));
    }
    if (!over) return true;
    (void)::epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, nullptr);
    const Transfer ended = std::move(t);
    transfers_.erase(found);
    if (ended.done) ended.done(ended.text);
    return true;
}

}  // namespace nightcap::webview::panel
