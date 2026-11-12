// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_TEXT_FILE_H_
#define NIGHTCAP_RUNTIME_TEXT_FILE_H_

#include <cstddef>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>

namespace nightcap::runtime {

inline constexpr std::size_t kNoReadLimit = std::numeric_limits<std::size_t>::max();

std::string ErrnoMessage(std::string_view action, int error_number);

bool WriteAll(int file, std::string_view contents);

struct TextRead {
  std::string text;
  std::string error;
  bool missing = false;

  explicit operator bool() const { return error.empty(); }
};

// Reads a regular file without following a symlink or blocking on a named
// pipe. A missing file is an error unless `missing_ok`. At most one byte past
// `limit` is read, enough to tell the file is larger. Errors name the file.
TextRead ReadTextFile(const std::filesystem::path& path, bool missing_ok, std::size_t limit = kNoReadLimit);

// Writes `contents` to a new mode-0600 file beside `target`, flushed to disk
// and ready to be linked or renamed into place. Empty on failure.
std::filesystem::path WritePrivateTemporary(const std::filesystem::path& target, std::string_view contents,
                                            std::string* error);

}  // namespace nightcap::runtime

#endif  // NIGHTCAP_RUNTIME_TEXT_FILE_H_
