// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

#include "nightcap/base/fd.h"
#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"
#include "nightcap/webview/protocol.h"

namespace nightcap::webview {

using HelperStart = Start;

class Helper {
public:
    virtual ~Helper() = default;
    virtual bool send(const Control& control) = 0;
    virtual std::vector<Event> drain() = 0;
    virtual int wake_fd() const = 0;
    virtual bool running() const = 0;
    virtual void close() = 0;
};

std::optional<std::filesystem::path> find_helper(const runtime::Environment& environment);
// With `display`, a PanelDisplay's client socket, that is the only display the helper sees.
Result<std::unique_ptr<Helper>> launch(const std::filesystem::path& helper, HelperStart start,
                                       UniqueFd display = UniqueFd());

}
