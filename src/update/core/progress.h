// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_UPDATE_PROGRESS_H_
#define NIGHTCAP_UPDATE_PROGRESS_H_

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace nightcap::update {

class Progress {
public:
    Progress() = default;
    explicit Progress(int descriptor) : descriptor_(descriptor) {}
    static Progress FromEnvironment();

    bool active() const { return descriptor_ >= 0; }
    void Send(std::string_view text) const;
    void Download(const std::string& name, std::uint64_t received, std::uint64_t total);

private:
    int descriptor_ = -1;
    std::chrono::steady_clock::time_point last_download_{};
    std::chrono::steady_clock::time_point first_download_{};
    bool downloading_ = false;
};

std::string FormatDownloadProgress(const std::string& name, std::uint64_t received, std::uint64_t total,
                                   double bytes_per_second);

}  // namespace nightcap::update

#endif  // NIGHTCAP_UPDATE_PROGRESS_H_
