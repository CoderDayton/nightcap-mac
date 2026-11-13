// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_ROBLOX_COOKIE_JAR_H_
#define NIGHTCAP_RUNTIME_ROBLOX_COOKIE_JAR_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::runtime {

class RobloxCookieJar {
 public:
  struct Cookie {
    std::string name;
    std::string value;
    std::string domain;
    std::string path;
    bool host_only = false;
    bool secure = false;
    std::int64_t expires = 0;
  };

  RobloxCookieJar() = default;
  RobloxCookieJar(const RobloxCookieJar&) = delete;
  RobloxCookieJar& operator=(const RobloxCookieJar&) = delete;
  RobloxCookieJar(RobloxCookieJar&&) noexcept = default;
  RobloxCookieJar& operator=(RobloxCookieJar&& other) noexcept;
  ~RobloxCookieJar();

  static RobloxCookieJar Parse(std::string_view json);
  std::string Serialize() const;

  void Replace(std::vector<Cookie> cookies, std::int64_t now);

  const std::vector<Cookie>& cookies() const { return cookies_; }

 private:
  std::vector<Cookie> cookies_;
};

inline constexpr std::string_view kRobloxCredentialCookie = ".ROBLOSECURITY";

}

#endif
