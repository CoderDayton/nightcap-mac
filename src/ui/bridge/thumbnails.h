// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QSize>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/session/server_status.h"

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
#include "nightcap/network/http_client.h"
#endif

namespace nightcap::ui {

// Only Roblox's image CDN, whatever a saved file or a reply says.
bool CdnImage(std::string_view url);

// Seconds since the epoch, or nullopt when the file is missing.
std::optional<std::int64_t> Written(const std::filesystem::path& file);
// True for a week after it was written.
bool Fresh(std::int64_t written);

// Saved as PNG, filling `size`, with the corners baked in: the launcher's software renderer draws a shader-rounded
// image upside down.
bool SaveThumbnail(const std::string& body, const std::filesystem::path& file, QSize size, double corner);

#ifdef NIGHTCAP_HAS_ONLINE_LOOKUPS
session::FetchText MakeFetch(std::shared_ptr<network::HttpClient> http);
#endif

}
