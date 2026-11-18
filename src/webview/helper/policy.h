// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "nightcap/webview/protocol.h"

namespace nightcap::webview {

struct Context;
struct Surface;

void connect_policy(Surface& surface);
void answer_navigation(Context& context, const Decision& decision);
void cancel_held_navigations(Context& context);

}
