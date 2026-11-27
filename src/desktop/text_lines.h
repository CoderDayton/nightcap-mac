// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cctype>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::desktop {

inline std::vector<std::string> split(std::string_view text, char separator) {
  std::vector<std::string> parts;
  while (true) {
    const std::size_t end = text.find(separator);
    parts.emplace_back(text.substr(0, end));
    if (end == std::string_view::npos) return parts;
    text.remove_prefix(end + 1);
  }
}

inline std::string_view trim(std::string_view text) {
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
  return text;
}

// Empty for a missing, unreadable or larger file.
inline std::vector<std::string> read_lines(const std::filesystem::path& path, std::size_t limit) {
  const runtime::TextRead read = runtime::ReadTextFile(path, true, limit);
  if (!read || read.missing || read.text.empty()) return {};
  std::vector<std::string> lines = split(read.text, '\n');
  if (lines.back().empty()) lines.pop_back();
  return lines;
}

// Creates the folder first; the file itself is private to the user.
inline Result<void> write_file(const std::filesystem::path& path, std::string_view text) {
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error) return fail("cannot create " + path.parent_path().string() + ": " + error.message());
  return runtime::AtomicWritePrivate(path, text);
}

}
