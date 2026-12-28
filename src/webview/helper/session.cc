// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/session.h"

#include <sys/stat.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

#include "helper/challenge_page.h"
#include "helper/surface.h"
#include "nightcap/network/proxy.h"
#include "nightcap/runtime/env.h"

namespace nightcap::webview {
namespace {

using Kind = CookieAction::Kind;

std::optional<network::Proxy> g_proxy;

struct Pending {
    Context* context;
    std::uint64_t ticket;
    Kind kind;
};

bool private_directory(const std::string& path) {
    if (g_mkdir_with_parents(path.c_str(), 0700) != 0) return false;
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) || S_ISLNK(info.st_mode)) {
        errno = ENOTDIR;
        return false;
    }
    return ::chmod(path.c_str(), 0700) == 0;
}

SoupCookie* soup_of(const Cookie& cookie) {
    SoupCookie* out = soup_cookie_new(cookie.name.c_str(), cookie.value.c_str(), cookie.domain.c_str(),
                                      cookie.path.c_str(), static_cast<int>(cookie.max_age));
    soup_cookie_set_secure(out, cookie.secure);
    return out;
}

SoupCookie* sign_in_of(const Cookie& cookie) {
    SoupCookie* out = soup_of(cookie);
    soup_cookie_set_secure(out, TRUE);
    soup_cookie_set_http_only(out, TRUE);
    soup_cookie_set_same_site_policy(out, SOUP_SAME_SITE_POLICY_LAX);
    return out;
}

WebKitCookieManager* manager(Context& context) { return webkit_network_session_get_cookie_manager(context.session); }

void on_added(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Pending> pending(static_cast<Pending*>(data));
    GError* error = nullptr;
    const bool ok = webkit_cookie_manager_add_cookie_finish(WEBKIT_COOKIE_MANAGER(source), result, &error) != FALSE;
    if (error != nullptr) g_error_free(error);
    Context& context = *pending->context;
    if (pending->kind == Kind::kAddSignIn)
        return run_cookie_actions(context, context.cookies.sign_in_done(pending->ticket, ok));
    if (pending->kind == Kind::kRepinSignIn) {
        if (!ok) std::fputs("[webview] could not keep the browser sign-in out of storage\n", stderr);
        return;
    }
    if (!ok) std::fputs("[webview] page cookie installation failed\n", stderr);
    run_cookie_actions(context, context.cookies.page_cookie_done());
}

void on_deleted(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Pending> pending(static_cast<Pending*>(data));
    GError* error = nullptr;
    const bool ok = webkit_cookie_manager_delete_cookie_finish(WEBKIT_COOKIE_MANAGER(source), result, &error) != FALSE;
    if (error != nullptr) g_error_free(error);
    Context& context = *pending->context;
    if (!ok) std::fputs("[webview] page cookie deletion failed\n", stderr);
    run_cookie_actions(context, context.cookies.page_cookie_done());
}

std::string text_or_empty(const char* text) { return text != nullptr ? text : ""; }

void on_queried(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Pending> pending(static_cast<Pending*>(data));
    GList* list = webkit_cookie_manager_get_cookies_finish(WEBKIT_COOKIE_MANAGER(source), result, nullptr);
    std::vector<StoredCookie> cookies;
    for (GList* item = list; item != nullptr; item = item->next) {
        auto* cookie = static_cast<SoupCookie*>(item->data);
        cookies.push_back(
            {text_or_empty(soup_cookie_get_name(cookie)), text_or_empty(soup_cookie_get_value(cookie)),
             text_or_empty(soup_cookie_get_domain(cookie)), text_or_empty(soup_cookie_get_path(cookie)),
             soup_cookie_get_secure(cookie) != FALSE, soup_cookie_get_http_only(cookie) != FALSE,
             soup_cookie_get_expires(cookie) != nullptr});
    }
    g_list_free_full(list, reinterpret_cast<GDestroyNotify>(soup_cookie_free));
    Context& context = *pending->context;
    CookieSync::Actions actions = context.cookies.query_done(pending->ticket, cookies);
    for (StoredCookie& cookie : cookies) wipe(cookie.value);
    run_cookie_actions(context, std::move(actions));
}

struct Clearing {
    Context* context;
    std::uint64_t ticket;
    std::size_t remaining = 0;
    bool ok = true;
};

void on_cleared(GObject* source, GAsyncResult* result, gpointer data) {
    auto* clearing = static_cast<Clearing*>(data);
    if (webkit_cookie_manager_delete_cookie_finish(WEBKIT_COOKIE_MANAGER(source), result, nullptr) == FALSE)
        clearing->ok = false;
    if (--clearing->remaining > 0) return;
    const std::unique_ptr<Clearing> done(clearing);
    run_cookie_actions(*done->context, done->context->cookies.sign_in_done(done->ticket, done->ok));
}

void on_listed_for_clear(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Pending> pending(static_cast<Pending*>(data));
    GList* list = webkit_cookie_manager_get_all_cookies_finish(WEBKIT_COOKIE_MANAGER(source), result, nullptr);
    auto clearing = std::make_unique<Clearing>(Clearing{pending->context, pending->ticket});
    std::vector<SoupCookie*> doomed;
    for (GList* item = list; item != nullptr; item = item->next) {
        auto* cookie = static_cast<SoupCookie*>(item->data);
        const StoredCookie stored{
            text_or_empty(soup_cookie_get_name(cookie)),
            {},
            text_or_empty(soup_cookie_get_domain(cookie)),
            text_or_empty(soup_cookie_get_path(cookie))};
        if (!sign_ins_to_clear({stored}).empty()) doomed.push_back(cookie);
    }
    clearing->remaining = doomed.size();
    if (doomed.empty()) {
        g_list_free_full(list, reinterpret_cast<GDestroyNotify>(soup_cookie_free));
        Context& context = *pending->context;
        return run_cookie_actions(context, context.cookies.sign_in_done(pending->ticket, true));
    }
    Clearing* owned = clearing.release();
    for (SoupCookie* cookie : doomed)
        webkit_cookie_manager_delete_cookie(WEBKIT_COOKIE_MANAGER(source), cookie, nullptr, on_cleared, owned);
    g_list_free_full(list, reinterpret_cast<GDestroyNotify>(soup_cookie_free));
}

void on_cookies_changed(WebKitCookieManager*, gpointer data) {
    auto* context = static_cast<Context*>(data);
    run_cookie_actions(*context, context->cookies.cookies_changed());
}

void configure_proxy(WebKitNetworkSession* session) {
    const runtime::ProcessEnvironment environment;
    g_proxy = network::proxy_from_environment(environment);
    if (!g_proxy) return;
    std::string url = network::proxy_url(*g_proxy, network::Credentials::kInclude);
    std::string shown = network::proxy_url(*g_proxy);
    for (std::string* text : {&url, &shown}) {
        if (text->starts_with("socks5h://")) text->replace(0, 10, "socks5://");
    }
    WebKitNetworkProxySettings* settings = webkit_network_proxy_settings_new(url.c_str(), nullptr);
    webkit_network_session_set_proxy_settings(session, WEBKIT_NETWORK_PROXY_MODE_CUSTOM, settings);
    webkit_network_proxy_settings_free(settings);
    wipe(url);
    const bool from_system = runtime::enabled(environment, "NIGHTCAP_USE_SYSTEM_PROXY");
    std::fprintf(stderr, "[webview] %s proxy applied: %s\n", from_system ? "normalized system" : "configured",
                 shown.c_str());
}

}

bool create_session(Context& context) {
    if (context.start.private_data) {
        context.session = webkit_network_session_new_ephemeral();
        if (context.session == nullptr) return false;
        webkit_cookie_manager_set_accept_policy(manager(context), WEBKIT_COOKIE_POLICY_ACCEPT_ALWAYS);
        webkit_network_session_set_itp_enabled(context.session, FALSE);
        webkit_network_session_set_tls_errors_policy(context.session, WEBKIT_TLS_ERRORS_POLICY_FAIL);
        configure_proxy(context.session);
        connect_challenge_downloads(context);
        std::fputs("[webview] private network session ready; nothing is kept\n", stderr);
        return true;
    }
    const std::string folder =
        std::getenv(runtime::kStudioWebProfileVariable) != nullptr ? "/nightcap/studio/webview" : "/nightcap/webview";
    const std::string data = g_get_user_data_dir() + folder;
    const std::string cache = g_get_user_cache_dir() + folder;
    if (!private_directory(data) || !private_directory(cache)) {
        std::fprintf(stderr, "[webview] cannot create private XDG WebKit storage: %s\n", std::strerror(errno));
        return false;
    }
    context.session = webkit_network_session_new(data.c_str(), cache.c_str());
    if (context.session == nullptr) return false;
    WebKitCookieManager* cookies = manager(context);
    webkit_cookie_manager_set_persistent_storage(cookies, (data + "/cookies.sqlite").c_str(),
                                                 WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
    webkit_cookie_manager_set_accept_policy(cookies, WEBKIT_COOKIE_POLICY_ACCEPT_ALWAYS);
    webkit_network_session_set_itp_enabled(context.session, FALSE);
    webkit_network_session_set_persistent_credential_storage_enabled(context.session, FALSE);
    webkit_network_session_set_tls_errors_policy(context.session, WEBKIT_TLS_ERRORS_POLICY_FAIL);
    configure_proxy(context.session);
    g_signal_connect(cookies, "changed", G_CALLBACK(on_cookies_changed), &context);
    connect_challenge_downloads(context);
    std::fputs("[webview] network session ready; cookies are kept, the sign-in is not\n", stderr);
    return true;
}

void run_cookie_actions(Context& context, CookieSync::Actions actions) {
    for (CookieAction& action : actions) {
        switch (action.kind) {
        case Kind::kAddPageCookie:
        case Kind::kAddSignIn:
        case Kind::kRepinSignIn: {
            SoupCookie* cookie =
                action.kind == Kind::kAddPageCookie ? soup_of(action.cookie) : sign_in_of(action.cookie);
            webkit_cookie_manager_add_cookie(manager(context), cookie, nullptr, on_added,
                                             new Pending{&context, action.ticket, action.kind});
            soup_cookie_free(cookie);
            break;
        }
        case Kind::kDeleteSignIn:
            webkit_cookie_manager_get_all_cookies(manager(context), nullptr, on_listed_for_clear,
                                                  new Pending{&context, action.ticket, action.kind});
            break;
        case Kind::kDeletePageCookie: {
            SoupCookie* cookie = soup_of(action.cookie);
            webkit_cookie_manager_delete_cookie(manager(context), cookie, nullptr, on_deleted,
                                                new Pending{&context, action.ticket, action.kind});
            soup_cookie_free(cookie);
            break;
        }
        case Kind::kQuery:
            webkit_cookie_manager_get_cookies(manager(context), "https://www.roblox.com/", nullptr, on_queried,
                                              new Pending{&context, action.ticket, action.kind});
            break;
        case Kind::kLoad:
            if (context.primary != nullptr && context.primary->view != nullptr && !context.terminating) {
                context.primary->page_on_roblox = classify_navigation(action.text) == PageAccess::kPrivileged;
                webkit_web_view_load_uri(context.primary->view, action.text.c_str());
            }
            break;
        case Kind::kReportSignIn:
            if (context.send({.kind = EventKind::kSignIn, .text = action.text},
                             "[webview] could not forward browser sign-in session")) {
                std::fputs("[webview] browser sign-in session captured\n", stderr);
            }
            break;
        case Kind::kReportSignedOut:
            if (context.send({.kind = EventKind::kSignedOut}, "[webview] could not forward the browser sign-out")) {
                std::fputs("[webview] browser sign-in session ended\n", stderr);
            }
            break;
        case Kind::kLog: std::fprintf(stderr, "%s\n", action.text.c_str()); break;
        case Kind::kFail: context.terminate(action.text.c_str()); break;
        }
        wipe(action.text);
        wipe(action.cookie.value);
    }
}

gboolean on_authenticate(WebKitWebView*, WebKitAuthenticationRequest* request, gpointer) {
    if (!webkit_authentication_request_is_for_proxy(request) || !g_proxy || g_proxy->username.empty()) return FALSE;
    if (webkit_authentication_request_is_retry(request)) {
        webkit_authentication_request_cancel(request);
        return TRUE;
    }
    WebKitCredential* credential =
        webkit_credential_new(g_proxy->username.c_str(), g_proxy->password.c_str(), WEBKIT_CREDENTIAL_PERSISTENCE_NONE);
    webkit_authentication_request_authenticate(request, credential);
    webkit_credential_free(credential);
    return TRUE;
}

}
