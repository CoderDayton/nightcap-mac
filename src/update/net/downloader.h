// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_DOWNLOADER_H_
#define NIGHTCAP_UPDATE_DOWNLOADER_H_

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "update/io/util.h"

namespace nightcap::update {

struct DownloadRequest {
    std::string url;
    std::vector<std::string> allowed_hosts;
    std::uint64_t max_bytes = 0;
    std::optional<std::uint64_t> expected_size;
    std::optional<std::string> expected_sha256;
    std::chrono::seconds connect_timeout{10};
    std::chrono::seconds total_timeout{0};
    long stall_bytes_per_second = 1024;
    std::chrono::seconds stall_time{60};
    int attempts = 3;
    std::chrono::milliseconds backoff_unit{2000};
    std::string ca_bundle;
    std::string accept;
    std::function<void(std::uint64_t received, std::uint64_t total)> on_progress;
    std::function<void()> on_retry;
};

bool HostAllowed(std::string_view host, const std::vector<std::string>& allowed);
Result<void> ValidateDownloadUrl(const std::string& url, const std::vector<std::string>& allowed);
std::string DownloadHost(const std::string& url);

Result<std::string> DownloadToMemory(const DownloadRequest& request);
Result<void> DownloadToFile(const DownloadRequest& request, const Path& destination);
// The file's size from one ranged request; never reads the body or follows a redirect.
Result<std::uint64_t> DownloadSize(const DownloadRequest& request);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_DOWNLOADER_H_
