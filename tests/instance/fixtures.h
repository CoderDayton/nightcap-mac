// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <stdlib.h>
#include <sys/stat.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include "../support/scratch.h"

namespace nightcap::instance::testing {

using TempDir = test_support::ScratchDir;

class ScopedVariable {
public:
    ScopedVariable(const char* name, std::optional<std::string> value) : name_(name) {
        if (const char* previous = ::getenv(name)) previous_ = previous;
        Assign(value);
    }
    ScopedVariable(const ScopedVariable&) = delete;
    ScopedVariable& operator=(const ScopedVariable&) = delete;
    ~ScopedVariable() { Assign(previous_); }

private:
    void Assign(const std::optional<std::string>& value) const {
        if (value) {
            ::setenv(name_.c_str(), value->c_str(), 1);
        } else {
            ::unsetenv(name_.c_str());
        }
    }

    std::string name_;
    std::optional<std::string> previous_;
};

inline std::string slurp(const std::filesystem::path& path) { return test_support::ReadFile(path); }

inline void put(const std::filesystem::path& path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

inline mode_t mode_of(const std::filesystem::path& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0 ? info.st_mode & 07777 : 0;
}

inline std::string wait_for_file(const std::filesystem::path& path,
                                 std::chrono::milliseconds wait = std::chrono::seconds(5)) {
    using Clock = std::chrono::steady_clock;
    std::error_code ignored;
    for (const auto deadline = Clock::now() + wait; Clock::now() < deadline;) {
        if (std::filesystem::exists(path, ignored)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return slurp(path);
}

inline std::filesystem::path write_report_script(const std::filesystem::path& folder) {
    const std::filesystem::path script = folder / "report.sh";
    put(script, R"sh(#!/bin/sh
{
  for argument in "$@"; do printf 'arg=%s\n' "$argument"; done
  printf 'mark=%s\n' "$SPAWN_MARK"
  printf 'cwd=%s\n' "$(pwd -P)"
  if [ -n "$MARKER" ] && [ -e "$MARKER" ]; then echo marker=present; else echo marker=absent; fi
  grep '^SigIgn:' /proc/$$/status
} > "$OUT.tmp"
mv "$OUT.tmp" "$OUT"
)sh");
    std::filesystem::permissions(script, std::filesystem::perms::owner_all);
    return script;
}

}
