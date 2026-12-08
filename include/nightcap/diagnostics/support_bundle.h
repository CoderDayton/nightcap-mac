// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::diagnostics {

inline constexpr std::string_view kSupportWatchVariable = "NIGHTCAP_SUPPORT_WATCH";
inline constexpr std::string_view kSupportLogVariable = "NIGHTCAP_SUPPORT_LOG";
inline constexpr int kSupportWatchFd = 3;
inline constexpr std::string_view kSupportBundlePrefix = "nightcap-support-";
inline constexpr std::size_t kSupportBundlesKept = 5;
inline constexpr std::size_t kDefaultSupportLogBytes = 256 * 1024;

enum class SupportReason { kCrash, kExitFailure };

struct SupportBundleRequest {
    SupportReason reason = SupportReason::kExitFailure;
    int exit_code = 1;
    std::filesystem::path source_log;
};

Result<std::optional<std::filesystem::path>> CollectFailureSupportBundle(const runtime::Environment& environment,
                                                                         const runtime::Paths& paths,
                                                                         const SupportBundleRequest& request);

struct SupportOutcome {
    bool crashed = false;
    int value = 0;
};

class SupportRecords {
public:
    void Feed(std::string_view bytes);
    std::optional<SupportBundleRequest> Request() const;
    // A crash after the app was asked to quit costs the player nothing.
    bool quitting() const { return quitting_; }

private:
    std::string partial_;
    bool quitting_ = false;
    std::optional<SupportOutcome> crash_;
    std::optional<SupportOutcome> exit_;
};

// The crash dialog's text from the end of a session log: what failed and in
// which library, then the error itself (an abort's message, the signal line
// and its frames). The dialog's folder button opens the report.
std::string CrashDialogMessage(std::string_view log, int signal_number);

int WatchSupportChannel(const runtime::Environment& environment, const runtime::Paths& paths, int fd,
                        const std::filesystem::path& source_log);

int RunSupportBundleWatcher(const runtime::Environment& environment, int fd, const std::filesystem::path& source_log);

class SupportWatch {
public:
    struct Options {
        std::filesystem::path program;
        std::vector<std::string> environment;
        std::filesystem::path source_log;
        int output_fd = -1;
    };

    static Result<SupportWatch> Start(const Options& options);

    SupportWatch(SupportWatch&& other) noexcept;
    SupportWatch& operator=(SupportWatch&& other) noexcept;
    SupportWatch(const SupportWatch&) = delete;
    SupportWatch& operator=(const SupportWatch&) = delete;
    ~SupportWatch();

    static void ReportExit(int status) noexcept;
    static void ReportSignal(int signal_number) noexcept;
    static void ReportQuitting() noexcept;

private:
    explicit SupportWatch(int fd) : fd_(fd) {}

    int fd_ = -1;
};

}
