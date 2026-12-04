// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "thumbnail_flags.h"

#include <nlohmann/json.hpp>

namespace nightcap::run {
namespace {

// The batch thumbnail fetcher's requests in flight. 20 requests one after another all succeed; 50 at once
// got 45 refusals.
constexpr const char* kMaxRequests = "DFIntBatchThumbnailMaxReqests";

}

std::string AddThumbnailFlags(std::string_view json) {
  nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
  if (!flags.is_object()) return std::string(json);
  if (!flags.contains(kMaxRequests)) flags[kMaxRequests] = "1";
  return flags.dump();
}

std::vector<std::string_view> ThumbnailFlagNames() { return {kMaxRequests}; }

}
