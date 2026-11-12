// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/compatibility_catalog.h"

#define JSON_NOEXCEPTION 1
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

#include "nightcap/update/payload_integrity.h"

namespace nightcap::update {
namespace {

constexpr std::size_t kMaximumManifestBytes = 4U * 1024U * 1024U;

bool LowerBuildId(std::string_view value) {
  if (value.size() != 32) {
    return false;
  }
  return std::all_of(value.begin(), value.end(), [](unsigned char character) {
    return std::isdigit(character) || (character >= 'a' && character <= 'f');
  });
}

bool ReadManifest(const std::filesystem::path& path, std::string* contents,
                  std::string* error) {
  const int descriptor = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (descriptor < 0) {
    *error = "compatibility manifest is unavailable: " + path.string();
    return false;
  }
  struct stat metadata = {};
  if (fstat(descriptor, &metadata) != 0 || !S_ISREG(metadata.st_mode) ||
      metadata.st_size < 0 ||
      static_cast<std::uintmax_t>(metadata.st_size) > kMaximumManifestBytes) {
    close(descriptor);
    *error = "compatibility manifest is not a bounded regular file";
    return false;
  }
  contents->clear();
  std::array<char, 16U * 1024U> buffer{};
  while (true) {
    const ssize_t bytes = read(descriptor, buffer.data(), buffer.size());
    if (bytes == 0) break;
    if (bytes < 0) {
      if (errno == EINTR) continue;
      close(descriptor);
      *error = "cannot read compatibility manifest";
      return false;
    }
    contents->append(buffer.data(), static_cast<std::size_t>(bytes));
  }
  close(descriptor);
  return true;
}

std::uint64_t TakeVersionPart(std::string_view* rest) {
  const std::size_t dot = rest->find('.');
  const std::string_view part = rest->substr(0, dot);
  *rest = dot == std::string_view::npos ? std::string_view() : rest->substr(dot + 1);
  std::uint64_t value = 0;
  const auto parsed = std::from_chars(part.data(), part.data() + part.size(), value);
  return parsed.ec == std::errc() && parsed.ptr == part.data() + part.size() ? value : 0;
}

}  // namespace

int CompareVersionNames(std::string_view left, std::string_view right) {
  while (!left.empty() || !right.empty()) {
    const std::uint64_t a = TakeVersionPart(&left);
    const std::uint64_t b = TakeVersionPart(&right);
    if (a != b) return a < b ? -1 : 1;
  }
  return 0;
}

CompatibilityCatalogResult LoadCompatibilityCatalog(
    const std::filesystem::path& path) {
  CompatibilityCatalogResult result;
  std::string contents;
  if (!ReadManifest(path, &contents, &result.error)) {
    return result;
  }
  const nlohmann::json document =
      nlohmann::json::parse(contents, nullptr, false, true);
  if (document.is_discarded() || !document.is_object() ||
      !document.contains("schema_version") ||
      !document["schema_version"].is_number_integer() ||
      document["schema_version"] != 1 || !document.contains("profiles") ||
      !document["profiles"].is_array()) {
    result.error = "compatibility manifest has an unsupported schema";
    return result;
  }
  for (const nlohmann::json& profile : document["profiles"]) {
    if (!profile.is_object()) continue;
    if ((profile.contains("status") && !profile["status"].is_string()) ||
        (profile.contains("default_allowed") &&
         !profile["default_allowed"].is_boolean())) {
      result.error = "compatibility profile flags have invalid types";
      return result;
    }
    if (profile.value("status", "") != "supported" ||
        !profile.value("default_allowed", false)) {
      continue;
    }
    if (!profile.contains("version_name") ||
        !profile["version_name"].is_string() ||
        !profile.contains("client_version") ||
        !profile["client_version"].is_string() ||
        !profile.contains("macho_uuid") ||
        !profile["macho_uuid"].is_string()) {
      result.error = "supported compatibility profile is incomplete";
      return result;
    }
    SupportedPayloadProfile supported;
    supported.version_name = profile["version_name"].get<std::string>();
    supported.client_version = profile["client_version"].get<std::string>();
    supported.build_id = profile["macho_uuid"].get<std::string>();
    std::transform(supported.build_id.begin(), supported.build_id.end(),
                   supported.build_id.begin(), [](unsigned char value) {
                     return static_cast<char>(std::tolower(value));
                   });
    if (supported.version_name.empty() ||
        !IsClientVersion(supported.client_version) ||
        !LowerBuildId(supported.build_id)) {
      result.error = "supported compatibility profile has invalid identity";
      return result;
    }
    result.profiles.push_back(std::move(supported));
  }
  if (result.profiles.empty()) {
    result.error = "compatibility manifest has no default-supported payload";
  }
  return result;
}

std::optional<SupportedPayloadProfile> PreferredSupportedProfile(
    const std::vector<SupportedPayloadProfile>& profiles) {
  if (profiles.empty()) return std::nullopt;
  return *std::max_element(profiles.begin(), profiles.end(),
                           [](const auto& left, const auto& right) {
                             return CompareVersionNames(left.version_name,
                                                        right.version_name) < 0;
                           });
}

std::optional<SupportedPayloadProfile> FindSupportedProfile(
    const std::vector<SupportedPayloadProfile>& profiles,
    std::string_view version_name, std::string_view client_version) {
  const auto found =
      std::find_if(profiles.begin(), profiles.end(), [&](const auto& profile) {
        return profile.version_name == version_name &&
               (client_version.empty() ||
                profile.client_version == client_version);
      });
  return found == profiles.end()
             ? std::nullopt
             : std::optional<SupportedPayloadProfile>(*found);
}

}  // namespace nightcap::update
