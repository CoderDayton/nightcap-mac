// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_CONFIG_STORE_H_
#define NIGHTCAP_CONFIG_STORE_H_

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

#include "nightcap/runtime/text_file.h"

namespace nightcap::config {

struct ConfigText {
  std::string text;
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

struct SaveResult {
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

// Reads config.yaml as text. The file must be a regular file; a symlink is
// refused.
ConfigText ReadConfigText(const std::filesystem::path& config_file);

// Replaces config.yaml with `text` in one step, with mode 0600. On any error
// the file on disk is left byte for byte as it was.
//
// `text` is first written beside the file and loaded the way Nightcap loads
// its configuration, with no environment overrides, so a value the loader
// rejects is never saved. `original` is the text the caller read and edited:
// when the file no longer holds it, something else changed the file and the
// save is refused. The file must exist and be a regular file.
SaveResult SaveConfigText(const std::filesystem::path& config_file,
                          std::string_view original, std::string_view text);

using runtime::kNoReadLimit;

// Reads a text file that may not exist. A missing file reads as empty text.
// A symlink or anything that is not a regular file is refused. At most one
// byte more than `limit` is read, so a text longer than `limit` means the
// file is larger than that.
ConfigText ReadOptionalTextFile(const std::filesystem::path& file,
                                std::size_t limit = kNoReadLimit);

// Given the path of a file holding the text about to be saved, returns why it
// must not be saved, or an empty string.
using TextFileCheck =
    std::function<std::string(const std::filesystem::path&)>;

// SaveConfigText for another text file, with `check` in place of the
// configuration loader. A missing file counts as holding empty text, and the
// save creates it. Its directory must exist.
SaveResult SaveCheckedTextFile(const std::filesystem::path& file,
                               std::string_view original,
                               std::string_view text,
                               const TextFileCheck& check);

}  // namespace nightcap::config

#endif  // NIGHTCAP_CONFIG_STORE_H_
