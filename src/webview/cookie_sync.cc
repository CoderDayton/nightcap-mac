// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cookie_sync.h"

#include <algorithm>
#include <utility>

namespace nightcap::webview {
namespace {

using Kind = CookieAction::Kind;

CookieAction log(std::string text) { return {.kind = Kind::kLog, .text = std::move(text)}; }

Cookie sign_in_cookie(std::string_view domain, std::string value = {}) {
    return {
        .name = std::string(kSignInCookieName),
        .value = std::move(value),
        .domain = std::string(domain),
        .path = "/",
        .secure = true};
}

bool captures(const StoredCookie& cookie) {
    return cookie.name == kSignInCookieName && cookie.path == "/" && cookie.secure && cookie.http_only &&
           std::find(kSignInDomains.begin(), kSignInDomains.end(), cookie.domain) != kSignInDomains.end() &&
           is_sign_in_value(cookie.value);
}

}

std::vector<StoredCookie> sign_ins_to_clear(const std::vector<StoredCookie>& cookies) {
    std::vector<StoredCookie> out;
    for (const StoredCookie& cookie : cookies) {
        if (cookie.name == kSignInCookieName && cookie.path == "/" &&
            std::find(kSignInDomains.begin(), kSignInDomains.end(), cookie.domain) != kSignInDomains.end()) {
            out.push_back(cookie);
        }
    }
    return out;
}

void wipe(std::string& text) {
    volatile char* bytes = text.data();
    for (std::size_t i = 0; i < text.size(); ++i) bytes[i] = 0;
    text.clear();
}

CookieSync::Actions CookieSync::start(const Start& start) {
    Actions out;
    if (started_) return out;
    started_ = true;
    if (target_.empty()) target_ = start.url;
    for (const Cookie& cookie : start.page_cookies) issue_page_cookie(out, cookie, true);
    for (const auto& [cookie, set] : early_cookies_) issue_page_cookie(out, cookie, set);
    early_cookies_.clear();
    Pending op = pending_sign_in_ ? std::move(*pending_sign_in_) : Pending{start.sign_in, start.sign_in_value};
    pending_sign_in_.reset();
    const bool set = op.mode == SignIn::kSet;
    apply_sign_in(out, std::move(op));
    if (!set) observed_ = std::string();
    settle(out);
    return out;
}

CookieSync::Actions CookieSync::sign_in(SignIn mode, std::string value) {
    Actions out;
    observed_.reset();
    if (pending_sign_in_) wipe(pending_sign_in_->value);
    if (!started_ || sign_in_outstanding_ > 0) {
        pending_sign_in_ = Pending{mode, std::move(value)};
        return out;
    }
    pending_sign_in_.reset();
    apply_sign_in(out, Pending{mode, std::move(value)});
    settle(out);
    return out;
}

void CookieSync::apply_sign_in(Actions& out, Pending op) {
    ++generation_;
    applied_mode_ = op.mode;
    sign_in_failed_ = false;
    observed_.reset();
    switch (op.mode) {
    case SignIn::kSet:
        out.push_back(
            {.kind = Kind::kAddSignIn, .cookie = sign_in_cookie(".roblox.com", op.value), .ticket = generation_});
        sign_in_outstanding_ = 1;
        break;
    case SignIn::kClear:
        out.push_back({.kind = Kind::kDeleteSignIn, .ticket = generation_});
        sign_in_outstanding_ = 1;
        break;
    case SignIn::kRetain:
        out.push_back(log("[webview] Roblox cookies retained before guest navigation"));
        sign_in_outstanding_ = 0;
        break;
    }
    wipe(op.value);
}

void CookieSync::issue_page_cookie(Actions& out, const Cookie& cookie, bool set) {
    out.push_back({.kind = set ? Kind::kAddPageCookie : Kind::kDeletePageCookie, .cookie = cookie});
    ++page_outstanding_;
}

void CookieSync::settle(Actions& out) {
    if (!started_ || stopped_) return;
    while (sign_in_outstanding_ == 0 && pending_sign_in_) {
        Pending op = std::move(*pending_sign_in_);
        pending_sign_in_.reset();
        apply_sign_in(out, std::move(op));
    }
    const bool sign_in_busy = sign_in_outstanding_ > 0;
    if (!loaded_ && !sign_in_busy && page_outstanding_ == 0) {
        loaded_ = true;
        out.push_back({.kind = Kind::kLoad, .text = std::move(target_)});
        wipe(target_);
    }
    if (query_wanted_ && !query_in_flight_ && !sign_in_busy) {
        query_wanted_ = false;
        query_in_flight_ = true;
        query_ticket_ = generation_;
        out.push_back({.kind = Kind::kQuery, .ticket = query_ticket_});
    }
}

CookieSync::Actions CookieSync::page_cookie(const Cookie& cookie, bool set) {
    Actions out;
    if (!started_) {
        if (early_cookies_.size() >= kMaxPageCookieOps) {
            out.push_back(log("[webview] rejected page cookie control"));
        } else {
            early_cookies_.emplace_back(cookie, set);
        }
        return out;
    }
    if (page_outstanding_ >= kMaxPageCookieOps) {
        out.push_back(log("[webview] rejected page cookie control"));
        return out;
    }
    issue_page_cookie(out, cookie, set);
    return out;
}

CookieSync::Actions CookieSync::load_url(std::string url) {
    Actions out;
    if (loaded_) {
        out.push_back({.kind = Kind::kLoad, .text = std::move(url)});
        return out;
    }
    wipe(target_);
    target_ = std::move(url);
    settle(out);
    return out;
}

CookieSync::Actions CookieSync::sign_in_done(std::uint64_t ticket, bool ok) {
    Actions out;
    if (ticket != generation_ || sign_in_outstanding_ == 0) return out;
    sign_in_failed_ = sign_in_failed_ || !ok;
    if (--sign_in_outstanding_ > 0) return out;
    if (!pending_sign_in_) {
        const bool set = applied_mode_ == SignIn::kSet;
        if (sign_in_failed_) {
            stopped_ = true;
            out.push_back({.kind = Kind::kFail, .text = set ? "cookie installation failed" : "cookie deletion failed"});
            return out;
        }
        out.push_back(log(set ? "[webview] Roblox cookie installed before navigation"
                              : "[webview] Roblox cookie deleted before navigation"));
        query_wanted_ = true;
    }
    settle(out);
    return out;
}

CookieSync::Actions CookieSync::page_cookie_done() {
    Actions out;
    if (page_outstanding_ > 0) --page_outstanding_;
    settle(out);
    return out;
}

CookieSync::Actions CookieSync::cookies_changed() {
    Actions out;
    if (!started_) return out;
    query_wanted_ = true;
    settle(out);
    return out;
}

CookieSync::Actions CookieSync::query_done(std::uint64_t ticket, const std::vector<StoredCookie>& cookies) {
    Actions out;
    if (!query_in_flight_ || ticket != query_ticket_) return out;
    query_in_flight_ = false;
    if (ticket != generation_ || sign_in_outstanding_ > 0 || pending_sign_in_) {
        query_wanted_ = true;
        settle(out);
        return out;
    }
    const auto candidate = std::find_if(cookies.begin(), cookies.end(), captures);
    if (candidate != cookies.end()) {
        if (candidate->persistent) {
            Cookie session = sign_in_cookie(candidate->domain, candidate->value);
            out.push_back({.kind = Kind::kRepinSignIn, .cookie = std::move(session)});
        }
        if (observed_ != candidate->value) {
            observed_ = candidate->value;
            out.push_back({.kind = Kind::kReportSignIn, .text = candidate->value});
        }
    } else {
        if (!observed_ || !observed_->empty()) out.push_back({.kind = Kind::kReportSignedOut});
        if (observed_) wipe(*observed_);
        observed_ = std::string();
    }
    settle(out);
    return out;
}

}
