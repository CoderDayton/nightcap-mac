// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/browser.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace nightcap::desktop {

bool IsBrowserUrl(std::string_view url) {
    if (url.find_first_of(std::string_view("\0\r\n", 3)) != std::string_view::npos) return false;
    return url.starts_with("https://") || url.starts_with("http://");
}

struct BrowserLauncher::State {
    BrowserTransport transport;
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::string> queue;
    bool busy = false;
    bool stopping = false;
    std::thread worker;

    void Run() {
        std::unique_lock lock(mutex);
        for (;;) {
            changed.wait(lock, [this] { return stopping || !queue.empty(); });
            if (stopping) return;
            const std::string url = std::move(queue.front());
            queue.pop_front();
            busy = true;
            lock.unlock();
            Open(url);
            lock.lock();
            busy = false;
            changed.notify_all();
        }
    }

    void Open(const std::string& url) {
        const PortalReply reply = transport.portal ? transport.portal(url) : PortalReply::kFailed;
        if (reply == PortalReply::kOpened) return;
        if (reply == PortalReply::kNoAnswer) {
            Log("[nightcap] desktop browser: the portal did not answer, so the page is not opened a second way");
            return;
        }
        if (!transport.fallback || !transport.fallback(url))
            Log("[nightcap] desktop browser: no browser opened the page");
    }

    void Log(std::string_view line) const {
        if (transport.log) transport.log(line);
    }
};

BrowserLauncher::BrowserLauncher(BrowserTransport transport) : state_(std::make_shared<State>()) {
    state_->transport = std::move(transport);
}

BrowserLauncher::~BrowserLauncher() {
    {
        const std::lock_guard lock(state_->mutex);
        state_->stopping = true;
    }
    state_->changed.notify_all();
    if (state_->worker.joinable()) state_->worker.join();
}

bool BrowserLauncher::Open(const std::string& url) {
    if (!IsBrowserUrl(url)) return false;
    const std::lock_guard lock(state_->mutex);
    if (state_->stopping) return false;
    state_->queue.push_back(url);
    if (!state_->worker.joinable()) state_->worker = std::thread([state = state_] { state->Run(); });
    state_->changed.notify_all();
    return true;
}

bool BrowserLauncher::WaitUntilIdle(std::chrono::milliseconds timeout) {
    std::unique_lock lock(state_->mutex);
    return state_->changed.wait_for(lock, timeout, [this] { return state_->queue.empty() && !state_->busy; });
}

}
