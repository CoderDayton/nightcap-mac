// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#pragma once

namespace nightcap::session {

enum class PingRating { kGood, kFair, kPoor };

PingRating RatePing(int ms);
PingRating RatePing(int ms, PingRating previous);

}
