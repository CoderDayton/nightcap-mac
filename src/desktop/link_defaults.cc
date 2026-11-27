// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "link_defaults.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>

#include "text_lines.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kSchemes[] = {"x-scheme-handler/roblox-player", "x-scheme-handler/roblox"};
constexpr std::string_view kDefaults = "[Default Applications]";
constexpr std::size_t kListLimit = 1024 * 1024;

std::string join(const std::vector<std::string>& lines) {
  std::string text;
  for (const std::string& line : lines) text += line + "\n";
  return text;
}

// The [Default Applications] lines of a mimeapps.list, as indexes into `lines`.
std::vector<std::size_t> default_lines(const std::vector<std::string>& lines) {
  std::vector<std::size_t> found;
  bool in_section = false;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string_view line = trim(lines[i]);
    if (line.starts_with('[')) {
      in_section = line == kDefaults;
    } else if (in_section && line.find('=') != std::string_view::npos) {
      found.push_back(i);
    }
  }
  return found;
}

std::string_view key_of(std::string_view line) { return trim(line.substr(0, line.find('='))); }
std::string_view value_of(std::string_view line) { return trim(line.substr(line.find('=') + 1)); }

bool has_default(const std::vector<fs::path>& files, std::string_view scheme) {
  for (const fs::path& file : files) {
    const std::vector<std::string> lines = read_lines(file, kListLimit);
    for (const std::size_t i : default_lines(lines)) {
      if (key_of(lines[i]) == scheme && !value_of(lines[i]).empty()) return true;
    }
  }
  return false;
}

}

Result<bool> take_roblox_links(const std::vector<fs::path>& lookup, const fs::path& user_file, std::string_view entry) {
  std::vector<std::string> missing;
  for (const std::string_view scheme : kSchemes) {
    if (!has_default(lookup, scheme)) missing.push_back(std::string(scheme) + "=" + std::string(entry));
  }
  if (missing.empty()) return false;
  std::vector<std::string> lines = read_lines(user_file, kListLimit);
  const auto header = std::ranges::find_if(lines, [](const std::string& line) { return trim(line) == kDefaults; });
  if (header == lines.end()) {
    if (!lines.empty()) lines.emplace_back();
    lines.emplace_back(kDefaults);
    lines.insert(lines.end(), missing.begin(), missing.end());
  } else {
    lines.insert(header + 1, missing.begin(), missing.end());
  }
  NIGHTCAP_TRY_VOID(write_file(user_file, join(lines)));
  return true;
}

Result<void> release_roblox_links(const fs::path& user_file, std::string_view entry) {
  std::vector<std::string> lines = read_lines(user_file, kListLimit);
  bool changed = false;
  std::vector<std::size_t> emptied;
  for (const std::size_t i : default_lines(lines)) {
    const std::string_view key = key_of(lines[i]);
    if (std::ranges::find(kSchemes, key) == std::end(kSchemes)) continue;
    std::string kept;
    for (const std::string& app : split(value_of(lines[i]), ';')) {
      if (app.empty()) continue;
      if (app == entry) {
        changed = true;
        continue;
      }
      kept += app + ";";
    }
    if (kept.empty()) {
      emptied.push_back(i);
    } else {
      lines[i] = std::string(key) + "=" + kept;
    }
  }
  if (!changed) return {};
  for (auto i = emptied.rbegin(); i != emptied.rend(); ++i) lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(*i));
  return write_file(user_file, join(lines));
}

}
