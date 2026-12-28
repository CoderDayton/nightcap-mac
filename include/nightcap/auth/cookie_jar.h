// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::auth {

struct Cookie {
    std::string name, value, domain, path;
    bool host_only = false, secure = false;
    std::int64_t expires = 0;

    friend bool operator==(const Cookie&, const Cookie&) = default;
};

inline constexpr std::string_view kSignInCookie = ".ROBLOSECURITY";
inline constexpr std::size_t kCookieJarLimit = 180;
inline constexpr std::size_t kCookieSizeLimit = 4096;

class CookieJar {
public:
    CookieJar() = default;
    CookieJar(const CookieJar&) = delete;
    CookieJar& operator=(const CookieJar&) = delete;
    CookieJar(CookieJar&& other) noexcept;
    CookieJar& operator=(CookieJar&& other) noexcept;
    ~CookieJar();

    static CookieJar parse(std::string_view json);
    std::string serialize() const;
    void replace(std::vector<Cookie> cookies, std::int64_t now);
    const std::vector<Cookie>& cookies() const { return cookies_; }

private:
    void wipe_all() noexcept;

    std::vector<Cookie> cookies_;
};

// Studio's `.ROBLOSECURITY`, from its jar; nullopt when it has none. Studio saves it under its own name,
// "/RobloxStudioAuth/.ROBLOSECURITY<user id>", so it isn't kept apart as the client's sign-in is.
Result<std::optional<std::string>> read_studio_sign_in(const std::filesystem::path& jar_file);

}
