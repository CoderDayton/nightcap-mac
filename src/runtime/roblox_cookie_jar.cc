// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/roblox_cookie_jar.h"

#include <cctype>
#include <cstdint>
#include <utility>

#include <nlohmann/json.hpp>

namespace nightcap::runtime {
namespace {

constexpr std::size_t kMaximumCookies = 180;
constexpr std::size_t kMaximumCookieBytes = 4096;

std::string Lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return out;
}

bool ValidName(std::string_view name) {
  if (name.empty()) {
    return false;
  }
  for (const char c : name) {
    const auto byte = static_cast<unsigned char>(c);
    if (byte <= 0x20 || byte >= 0x7f || c == '=' || c == ';' || c == ',') {
      return false;
    }
  }
  return true;
}

bool ValidValue(std::string_view value) {
  for (const char c : value) {
    const auto byte = static_cast<unsigned char>(c);
    if (byte < 0x20 || byte == 0x7f || c == ';') {
      return false;
    }
  }
  return true;
}

bool Expired(const RobloxCookieJar::Cookie& cookie, std::int64_t now) {
  return cookie.expires != 0 && cookie.expires <= now;
}

bool StorableCookie(const RobloxCookieJar::Cookie& cookie) {
  return ValidName(cookie.name) && ValidValue(cookie.value) &&
         (cookie.name != kRobloxCredentialCookie || cookie.value.empty()) &&
         cookie.name.size() + 1 + cookie.value.size() <= kMaximumCookieBytes &&
         !cookie.domain.empty() && !cookie.path.empty() && cookie.path.front() == '/';
}

bool ReadString(const nlohmann::json& entry, const char* key, std::string* out) {
  const auto field = entry.find(key);
  if (field == entry.end()) {
    return true;
  }
  if (!field->is_string()) {
    return false;
  }
  *out = field->get<std::string>();
  return true;
}

bool ReadBool(const nlohmann::json& entry, const char* key, bool* out) {
  const auto field = entry.find(key);
  if (field == entry.end()) {
    return true;
  }
  if (!field->is_boolean()) {
    return false;
  }
  *out = field->get<bool>();
  return true;
}

bool ReadTime(const nlohmann::json& entry, const char* key, std::int64_t* out) {
  const auto field = entry.find(key);
  if (field == entry.end()) {
    return true;
  }
  if (field->is_number_unsigned()) {
    const auto value = field->get<std::uint64_t>();
    if (value > static_cast<std::uint64_t>(INT64_MAX)) {
      return false;
    }
    *out = static_cast<std::int64_t>(value);
    return true;
  }
  if (!field->is_number_integer()) {
    return false;
  }
  *out = field->get<std::int64_t>();
  return *out >= 0;
}

void Wipe(std::string* value) {
  volatile char* bytes = value->empty() ? nullptr : value->data();
  for (std::size_t index = 0; index < value->size(); ++index) {
    bytes[index] = '\0';
  }
  value->clear();
}

}

RobloxCookieJar::~RobloxCookieJar() {
  for (Cookie& cookie : cookies_) {
    Wipe(&cookie.value);
  }
}

RobloxCookieJar& RobloxCookieJar::operator=(RobloxCookieJar&& other) noexcept {
  if (this != &other) {
    for (Cookie& cookie : cookies_) {
      Wipe(&cookie.value);
    }
    cookies_ = std::move(other.cookies_);
    other.cookies_.clear();
  }
  return *this;
}

RobloxCookieJar RobloxCookieJar::Parse(std::string_view json) {
  RobloxCookieJar jar;
  const nlohmann::json document = nlohmann::json::parse(json, nullptr, false);
  if (document.is_discarded() || !document.is_object()) {
    return jar;
  }
  const auto list = document.find("cookies");
  if (list == document.end() || !list->is_array()) {
    return jar;
  }
  for (const nlohmann::json& entry : *list) {
    if (!entry.is_object() || jar.cookies_.size() >= kMaximumCookies) {
      continue;
    }
    Cookie cookie;
    const bool typed = ReadString(entry, "name", &cookie.name) &&
                       ReadString(entry, "value", &cookie.value) &&
                       ReadString(entry, "domain", &cookie.domain) &&
                       ReadString(entry, "path", &cookie.path) &&
                       ReadBool(entry, "host_only", &cookie.host_only) &&
                       ReadBool(entry, "secure", &cookie.secure) &&
                       ReadTime(entry, "expires", &cookie.expires);
    cookie.domain = Lower(cookie.domain);
    if (!typed || !StorableCookie(cookie)) {
      Wipe(&cookie.value);
      continue;
    }
    jar.cookies_.push_back(std::move(cookie));
  }
  return jar;
}

std::string RobloxCookieJar::Serialize() const {
  nlohmann::json list = nlohmann::json::array();
  for (const Cookie& cookie : cookies_) {
    list.push_back({{"name", cookie.name},
                    {"value", cookie.value},
                    {"domain", cookie.domain},
                    {"path", cookie.path},
                    {"host_only", cookie.host_only},
                    {"secure", cookie.secure},
                    {"expires", cookie.expires}});
  }
  return nlohmann::json{{"version", 1}, {"cookies", std::move(list)}}.dump();
}

void RobloxCookieJar::Replace(std::vector<Cookie> cookies, std::int64_t now) {
  for (Cookie& cookie : cookies_) {
    Wipe(&cookie.value);
  }
  cookies_.clear();
  for (Cookie& cookie : cookies) {
    cookie.domain = Lower(cookie.domain);
    if (cookie.name == kRobloxCredentialCookie) Wipe(&cookie.value);
    if (cookies_.size() < kMaximumCookies && !Expired(cookie, now) && StorableCookie(cookie)) {
      cookies_.push_back(std::move(cookie));
    } else {
      Wipe(&cookie.value);
    }
  }
}

}
