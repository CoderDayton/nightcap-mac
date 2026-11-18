// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>

#include <webkit/webkit.h>

namespace nightcap::webview {

struct Context;
struct Surface;

inline constexpr std::size_t kMaxChallengePageBytes = 4u << 20;

void connect_challenge_downloads(Context& context);
bool divert_challenge_response(Surface& surface, WebKitPolicyDecision* decision);

}
