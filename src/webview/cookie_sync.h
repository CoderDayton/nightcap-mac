// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/webview/protocol.h"

namespace nightcap::webview {

inline constexpr std::string_view kSignInCookieName = ".ROBLOSECURITY";
inline constexpr std::array<std::string_view, 3> kSignInDomains = {".roblox.com", "roblox.com", "www.roblox.com"};
inline constexpr std::size_t kMaxPageCookieOps = 64;

void wipe(std::string& text);

struct StoredCookie {
    std::string name, value, domain, path;
    bool secure = false, http_only = false, persistent = false;
};

std::vector<StoredCookie> sign_ins_to_clear(const std::vector<StoredCookie>& cookies);

struct CookieAction {
    enum class Kind {
        kAddPageCookie,
        kDeletePageCookie,
        kAddSignIn,
        kRepinSignIn,
        kDeleteSignIn,
        kQuery,
        kLoad,
        kReportSignIn,
        kReportSignedOut,
        kLog,
        kFail,
    };
    Kind kind = Kind::kLog;
    std::string text{};
    Cookie cookie{};
    std::uint64_t ticket = 0;
};

class CookieSync {
public:
    using Actions = std::vector<CookieAction>;

    Actions start(const Start& start);
    Actions sign_in(SignIn mode, std::string value);
    Actions page_cookie(const Cookie& cookie, bool set);
    Actions load_url(std::string url);
    Actions sign_in_done(std::uint64_t ticket, bool ok);
    Actions page_cookie_done();
    Actions cookies_changed();
    Actions query_done(std::uint64_t ticket, const std::vector<StoredCookie>& cookies);

    bool loaded() const { return loaded_; }

private:
    struct Pending {
        SignIn mode = SignIn::kRetain;
        std::string value{};
    };

    void apply_sign_in(Actions& out, Pending op);
    void issue_page_cookie(Actions& out, const Cookie& cookie, bool set);
    void settle(Actions& out);

    bool started_ = false;
    bool stopped_ = false;
    bool loaded_ = false;
    std::string target_;
    std::optional<Pending> pending_sign_in_;
    std::vector<std::pair<Cookie, bool>> early_cookies_;
    std::uint64_t generation_ = 0;
    SignIn applied_mode_ = SignIn::kRetain;
    std::size_t sign_in_outstanding_ = 0;
    bool sign_in_failed_ = false;
    std::size_t page_outstanding_ = 0;
    bool query_in_flight_ = false;
    bool query_wanted_ = false;
    std::uint64_t query_ticket_ = 0;
    std::optional<std::string> observed_;
};

}
