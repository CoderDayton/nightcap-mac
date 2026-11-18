// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/instance/launch_link.h"

#include <array>

namespace nightcap::instance {
namespace {

constexpr std::string_view kRedacted = "[redacted]";
constexpr std::array<std::string_view, 2> kLaunchPrefixes = {"roblox-player:", "roblox:"};
constexpr std::array<std::string_view, 3> kRedactedPrefixes = {"roblox-player:", "roblox:", "gameinfo:"};

char lower(char byte) { return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte - 'A' + 'a') : byte; }

bool alphanumeric(char byte) {
  return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9');
}

bool starts_with_folded(std::string_view text, std::string_view prefix) {
  if (text.size() < prefix.size()) return false;
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    if (lower(text[i]) != prefix[i]) return false;
  }
  return true;
}

bool control(unsigned char byte) { return byte < 0x20 || byte == 0x7f; }

bool ends_value(char byte) {
  const auto value = static_cast<unsigned char>(byte);
  return value <= 0x20 || value == 0x7f || byte == '"' || byte == '\'' || byte == '<' || byte == '>' || byte == '`';
}

}

bool is_roblox_launch_link(std::string_view text) {
  if (text.size() > kMaximumLaunchLinkBytes) return false;
  bool prefixed = false;
  for (const std::string_view prefix : kLaunchPrefixes) prefixed = prefixed || starts_with_folded(text, prefix);
  if (!prefixed) return false;
  for (const char byte : text) {
    if (control(static_cast<unsigned char>(byte))) return false;
  }
  return true;
}

std::string redact_launch_links(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  std::size_t at = 0;
  while (at < text.size()) {
    std::size_t matched = 0;
    if (at == 0 || !alphanumeric(text[at - 1])) {
      for (const std::string_view prefix : kRedactedPrefixes) {
        if (starts_with_folded(text.substr(at), prefix)) {
          matched = prefix.size();
          break;
        }
      }
    }
    if (matched == 0) {
      out.push_back(text[at++]);
      continue;
    }
    std::size_t end = at + matched;
    while (end < text.size() && !ends_value(text[end])) ++end;
    out.append(text.substr(at, matched));
    if (end > at + matched) out.append(kRedacted);
    at = end;
  }
  return out;
}

}
