// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/settings/update_validator.h"

#include <unistd.h>

#include <array>
#include <filesystem>
#include <memory>
#include <mutex>

#include "nightcap/config/yaml_document.h"
#include "nightcap/runtime/text_file.h"
#include "nightcap/update/update_config.h"

namespace nightcap::settings {
namespace {

constexpr std::array<std::string_view, 6> kUpdateKeys{"version",
                                                       "updates.automatic",
                                                       "updates.nightcap_automatic",
                                                       "updates.launch_after_update",
                                                       "updates.testing_latest_only",
                                                       "updates.source"};

std::optional<std::string> Fingerprint(std::string_view candidate) {
  std::string print;
  for (const std::string_view key : kUpdateKeys) {
    const config::KeyValue value = config::GetConfigValue(candidate, key);
    if (!value) return std::nullopt;
    print += value.found ? "1" : "0";
    print += value.value;
    print += '\0';
  }
  return print;
}

std::optional<std::string> LoadCandidate(std::string_view candidate) {
  std::error_code error;
  const std::filesystem::path directory = std::filesystem::temp_directory_path(error);
  if (error) return "cannot check the updates section: " + error.message();
  Result<std::filesystem::path> copy =
      runtime::WritePrivateTemporary(directory / "nightcap-updates-check.yaml", candidate);
  if (!copy) return "cannot check the updates section: " + copy.error().message;
  const Result<update::UpdateConfig> loaded = update::LoadUpdateConfig(*copy);
  ::unlink(copy->c_str());
  if (loaded) return std::nullopt;
  std::string message = loaded.error().message;
  if (const std::string prefix = copy->string() + ": "; message.starts_with(prefix)) message.erase(0, prefix.size());
  return message;
}

struct Memo {
  std::mutex lock;
  std::optional<std::string> print;
  std::optional<std::string> verdict;
};

}

ConfigValidator UpdatesValidator() {
  auto memo = std::make_shared<Memo>();
  return [memo](std::string_view candidate) -> std::optional<std::string> {
    const std::optional<std::string> print = Fingerprint(candidate);
    const std::lock_guard guard(memo->lock);
    if (print && memo->print == print) return memo->verdict;
    std::optional<std::string> verdict = LoadCandidate(candidate);
    if (verdict && verdict->starts_with("cannot check")) return verdict;
    memo->print = print;
    memo->verdict = verdict;
    return verdict;
  };
}

}
