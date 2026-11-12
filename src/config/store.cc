// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/config/store.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "nightcap/config/load.h"
#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::config {
namespace {

// Validation reads the file alone. With the process environment, a variable
// such as NIGHTCAP_VSYNC would replace the file's value and hide a bad one.
class NoEnvironment final : public runtime::Environment {
 public:
  std::optional<std::string> Get(std::string_view) const override {
    return std::nullopt;
  }
};

ConfigText ReadText(const std::filesystem::path& path, bool missing_ok, std::size_t limit = kNoReadLimit) {
  runtime::TextRead read = runtime::ReadTextFile(path, missing_ok, limit);
  return ConfigText{std::move(read.text), std::move(read.error)};
}

// Publishes `text` as `config_file` once `check` accepts it. `may_be_missing`
// lets the save create the file.
SaveResult Save(const std::filesystem::path& config_file,
                std::string_view original, std::string_view text,
                bool may_be_missing, const TextFileCheck& check) {
  SaveResult result;
  if (config_file.empty() || config_file.filename().empty()) {
    result.error = "the path must name a file";
    return result;
  }
  const std::string name = config_file.filename().string() + ": ";
  // A file longer than `original` has changed, so no more of it is read.
  const ConfigText current = ReadText(config_file, may_be_missing, original.size());
  if (!current) {
    result.error = current.error;
    return result;
  }
  if (current.text != original) {
    result.error = name + "the file changed on disk since it was read";
    return result;
  }

  std::filesystem::path parent = config_file.parent_path();
  if (parent.empty()) {
    parent = ".";
  }
  const std::filesystem::path temporary = runtime::WritePrivateTemporary(config_file, text, &result.error);
  if (temporary.empty()) return result;
  const auto discard_temporary = [&temporary]() { (void)unlink(temporary.c_str()); };

  // The bytes that would be published are the bytes that get checked.
  result.error = check(temporary);
  if (!result.error.empty()) {
    discard_temporary();
    return result;
  }

  if (rename(temporary.c_str(), config_file.c_str()) != 0) {
    result.error = name + runtime::ErrnoMessage("cannot replace the file", errno);
    discard_temporary();
    return result;
  }
  // The rename is what a reader sees. Flushing the directory only makes it
  // survive a power cut, so a failure here does not undo the save.
  const int directory =
      open(parent.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY);
  if (directory >= 0) {
    (void)fsync(directory);
    (void)close(directory);
  }
  return result;
}

}  // namespace

ConfigText ReadConfigText(const std::filesystem::path& config_file) {
  return ReadText(config_file, false);
}

SaveResult SaveConfigText(const std::filesystem::path& config_file,
                          std::string_view original, std::string_view text) {
  // Settings the file already had that this build leaves out, such as ones a
  // nightly build wrote, may stay as they are. A save that adds or changes
  // one is refused. Save() refuses unless the file still holds `original`.
  std::vector<std::pair<std::string, std::string>> already_ignored;
  for (const IgnoredKey& ignored : LoadText(NoEnvironment(), original).ignored) {
    already_ignored.emplace_back(ignored.key, ignored.value);
  }
  return Save(config_file, original, text, false,
              [&already_ignored](const std::filesystem::path& candidate) {
                const LoadResult loaded = Load(NoEnvironment(), candidate);
                if (!loaded) return loaded.error;
                for (const IgnoredKey& ignored : loaded.ignored) {
                  if (std::find(already_ignored.begin(), already_ignored.end(),
                                std::pair(ignored.key, ignored.value)) ==
                      already_ignored.end()) {
                    return ignored.reason;
                  }
                }
                return std::string();
              });
}

ConfigText ReadOptionalTextFile(const std::filesystem::path& file,
                                std::size_t limit) {
  return ReadText(file, true, limit);
}

SaveResult SaveCheckedTextFile(const std::filesystem::path& file,
                               std::string_view original,
                               std::string_view text,
                               const TextFileCheck& check) {
  return Save(file, original, text, true, check);
}

}  // namespace nightcap::config
