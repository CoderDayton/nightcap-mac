// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace nightcap::run {

// `json` (fflags.json merged) with the client fetching one thumbnail batch at a time, at most 4 a
// second. Roblox answers more than 5 batch requests a second from one address with 429 Too Many
// Requests, which leaves whole pages of images blank; the client's default is 2 in flight, started up
// to 60 times a second. A value `json` already sets stays.
std::string AddThumbnailFlags(std::string_view json);

// Every flag AddThumbnailFlags can set: the client must be told to accept each.
std::vector<std::string_view> ThumbnailFlagNames();

}
