// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::runtime {

inline constexpr std::size_t kNoReadLimit = SIZE_MAX;

std::string ErrnoMessage(std::string_view action, int error_number);

bool WriteAll(int fd, std::string_view bytes);

struct TextRead {
    std::string text;
    std::string error;
    bool missing = false;

    explicit operator bool() const { return error.empty(); }
};

TextRead ReadTextFile(const std::filesystem::path& path, bool missing_ok, std::size_t limit = kNoReadLimit);

Result<std::string> ReadTextTail(const std::filesystem::path& path, std::size_t max_bytes);

Result<std::filesystem::path> WritePrivateTemporary(const std::filesystem::path& target, std::string_view contents);

Result<void> AtomicWritePrivate(const std::filesystem::path& target, std::string_view contents);

Result<void> CreatePrivateFile(const std::filesystem::path& path, std::string_view contents);

enum class ExistingDirectory { kMakePrivate, kKeepMode };

Result<void> EnsurePrivateDirectory(const std::filesystem::path& path,
                                    ExistingDirectory existing = ExistingDirectory::kMakePrivate);

}
