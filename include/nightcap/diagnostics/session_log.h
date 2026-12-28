// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::diagnostics {

inline constexpr std::string_view kSessionLogWriterFlag = "--session-log-writer";
inline constexpr std::string_view kLogTruncatedLine = "[nightcap] log truncated\n";
inline constexpr std::size_t kSessionLogsKept = 20;
inline constexpr std::size_t kCopiedLogBytes = 1u << 20;
inline constexpr std::uint64_t kSessionLogByteCap = 64ull << 20;

struct SessionLogOptions {
    std::filesystem::path writer;
    std::chrono::system_clock::time_point started_at = std::chrono::system_clock::now();
    std::uint64_t byte_cap = kSessionLogByteCap;
    std::filesystem::path logs_root{};
    // Processes this one started may write on after it ends, so the writer stays until the last of them closes.
    bool outlives_us = false;
};

class SessionLog {
public:
    static SessionLog Start(const runtime::Environment& environment, const runtime::Paths& paths,
                            const SessionLogOptions& options);

    SessionLog() = default;
    SessionLog(const SessionLog&) = delete;
    SessionLog(SessionLog&& other) noexcept;
    ~SessionLog();

    SessionLog& operator=(const SessionLog&) = delete;
    SessionLog& operator=(SessionLog&& other) noexcept;

    explicit operator bool() const { return active_; }
    bool active() const { return active_; }
    bool attempted() const { return attempted_; }
    int terminal_stderr() const { return original_stderr_; }
    const std::filesystem::path& path() const { return path_; }
    const std::filesystem::path& latest_path() const { return latest_path_; }
    const std::string& error() const { return error_; }
    const std::string& warning() const { return warning_; }

    std::string Header(const runtime::Environment& environment, const runtime::Paths& paths,
                       std::string_view graphics_backend) const;
    void Stop();

private:
    void Release();

    bool active_ = false;
    bool attempted_ = false;
    int original_stdout_ = -1;
    int original_stderr_ = -1;
    pid_t writer_ = -1;
    bool outlives_us_ = false;
    std::chrono::system_clock::time_point started_at_{};
    std::filesystem::path path_;
    std::filesystem::path latest_path_;
    std::string error_;
    std::string warning_;
};

int RunSessionLogWriter(int argc, char** argv);

Result<std::string> ReadLatestSessionLog(const std::filesystem::path& logs_root,
                                         std::size_t max_bytes = kCopiedLogBytes);

}
