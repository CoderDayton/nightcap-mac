// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update/core/progress.h"

#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "nightcap/desktop/dialog_packets.h"

namespace nightcap::update {
namespace {

constexpr std::size_t kMaximumPacketBytes = desktop::kDialogPacketBytes - 1;

std::string OneDecimal(double value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f", value);
    return text;
}

}  // namespace

Progress Progress::FromEnvironment() {
    const char* value = std::getenv("NIGHTCAP_UPDATE_PROGRESS_FD");
    if (value == nullptr || *value == '\0') return Progress();
    char* end = nullptr;
    const long descriptor = std::strtol(value, &end, 10);
    if (end == value || *end != '\0' || descriptor < 0 || descriptor > 65535) return Progress();
    return Progress(static_cast<int>(descriptor));
}

void Progress::Send(std::string_view text) const {
    if (descriptor_ < 0) return;
    std::string packet(1, desktop::kPacketProgress);
    packet.append(text.substr(0, kMaximumPacketBytes - 1));
    (void)send(descriptor_, packet.data(), packet.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
}

void Progress::Download(const std::string& name, std::uint64_t received, std::uint64_t total) {
    if (descriptor_ < 0) return;
    const auto now = std::chrono::steady_clock::now();
    if (!downloading_) {
        downloading_ = true;
        first_download_ = now;
        last_download_ = now - std::chrono::seconds(2);
    }
    if (now - last_download_ < std::chrono::milliseconds(250)) return;
    last_download_ = now;
    const double seconds = std::chrono::duration<double>(now - first_download_).count();
    Send(FormatDownloadProgress(name, received, total, seconds > 0 ? static_cast<double>(received) / seconds : 0));
    if (total == 0) return;
    const std::string percent =
        desktop::kPacketPercent + std::to_string(std::min<std::uint64_t>(received * 100 / total, 100));
    (void)send(descriptor_, percent.data(), percent.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
}

std::string FormatDownloadProgress(const std::string& name, std::uint64_t received, std::uint64_t total,
                                   double bytes_per_second) {
    std::string rate = bytes_per_second >= 1024.0 * 1024.0
                           ? OneDecimal(bytes_per_second / (1024.0 * 1024.0)) + " MiB/s"
                           : std::to_string(static_cast<std::uint64_t>(bytes_per_second / 1024.0)) + " KiB/s";
    std::string text = "Downloading " + name + "... " + std::to_string(received >> 20);
    if (total > 0) text += " of " + std::to_string(total >> 20);
    return text + " MiB at " + rate;
}

}  // namespace nightcap::update
