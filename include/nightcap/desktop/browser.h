// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace nightcap::desktop {

bool IsBrowserUrl(std::string_view url);

enum class PortalReply { kOpened, kFailed, kNoAnswer };

struct BrowserTransport {
    std::function<PortalReply(const std::string& url)> portal;
    std::function<bool(const std::string& url)> fallback;
    std::function<void(std::string_view line)> log;
};

class BrowserLauncher {
public:
    explicit BrowserLauncher(BrowserTransport transport);
    BrowserLauncher(const BrowserLauncher&) = delete;
    BrowserLauncher& operator=(const BrowserLauncher&) = delete;
    ~BrowserLauncher();

    bool Open(const std::string& url);
    bool WaitUntilIdle(std::chrono::milliseconds timeout);

private:
    struct State;
    std::shared_ptr<State> state_;
};

bool OpenInDesktopBrowser(const std::string& url);

}
