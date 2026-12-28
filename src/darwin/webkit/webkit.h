// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <memory>

#include "nightcap/base/fd.h"
#include "nightcap/base/result.h"
#include "nightcap/webview/host.h"

namespace nightcap::darwin::webkit {

using Page = webview::Helper;
// `display` is the Wayland connection of a page in a panel, or empty.
using Opener = std::function<Result<std::unique_ptr<Page>>(webview::Start start, UniqueFd display)>;

void set_opener(Opener opener);
void pump();

}
