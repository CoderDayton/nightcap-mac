// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>

namespace nightcap::diagnostics {

inline constexpr int kWriterStdoutInFd = 3;
inline constexpr int kWriterStderrInFd = 4;
inline constexpr int kWriterFileFd = 5;

struct LogWriterFds {
    int stdout_in = kWriterStdoutInFd;
    int stderr_in = kWriterStderrInFd;
    int stdout_out = 1;
    int stderr_out = 2;
    int file = kWriterFileFd;
};

void RunLogWriterLoop(const LogWriterFds& fds, std::uint64_t byte_cap);

}
