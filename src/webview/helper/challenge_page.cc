// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/challenge_page.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>

#include "cookie_sync.h"
#include "helper/surface.h"
#include "nightcap/webview/roblox_url.h"

namespace nightcap::webview {
namespace {

struct ChallengeDownload {
    Context* context = nullptr;
    Surface* surface = nullptr;
    std::string path;
    bool failed = false;
    bool oversized = false;
};

Surface* surface_of(Context& context, WebKitWebView* view) {
    for (const auto& surface : context.surfaces) {
        if (surface->view == view && view != nullptr) return surface.get();
    }
    return nullptr;
}

std::optional<std::string> read_private(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return std::nullopt;
    std::string bytes;
    char buffer[65536];
    for (;;) {
        const ssize_t got = ::read(fd, buffer, sizeof buffer);
        if (got == 0) break;
        if (got < 0 || bytes.size() + static_cast<std::size_t>(got) > kMaxChallengePageBytes) {
            ::close(fd);
            return std::nullopt;
        }
        bytes.append(buffer, static_cast<std::size_t>(got));
    }
    ::close(fd);
    return bytes;
}

void load_normally(Surface& surface, const char* why) {
    std::fprintf(stderr, "[webview] challenge page %s; loading it normally\n", why);
    surface.skip_next_response = true;
    if (surface.view != nullptr) webkit_web_view_load_uri(surface.view, surface.challenge_uri.c_str());
}

gboolean on_decide_destination(WebKitDownload* download, gchar*, gpointer data) {
    auto* challenge = static_cast<ChallengeDownload*>(data);
    webkit_download_set_allow_overwrite(download, TRUE);
    webkit_download_set_destination(download, challenge->path.c_str());
    return TRUE;
}

void on_received(WebKitDownload* download, guint64, gpointer data) {
    auto* challenge = static_cast<ChallengeDownload*>(data);
    if (!challenge->oversized && webkit_download_get_received_data_length(download) > kMaxChallengePageBytes) {
        challenge->oversized = true;
        webkit_download_cancel(download);
    }
}

void on_failed(WebKitDownload*, GError*, gpointer data) { static_cast<ChallengeDownload*>(data)->failed = true; }

void on_finished(WebKitDownload*, gpointer data) {
    auto* challenge = static_cast<ChallengeDownload*>(data);
    Surface* surface =
        surface_of(*challenge->context, challenge->surface != nullptr ? challenge->surface->view : nullptr);
    std::optional<std::string> page;
    if (!challenge->failed && !challenge->oversized) page = read_private(challenge->path);
    ::unlink(challenge->path.c_str());
    if (surface == nullptr || challenge->context->terminating) return;
    surface->challenge_download = false;
    if (!page) {
        load_normally(*surface, challenge->oversized ? "is over 4 MiB" : "download failed");
        return;
    }
    surface->skip_next_response = true;
    GBytes* bytes = g_bytes_new(page->data(), page->size());
    webkit_web_view_load_bytes(surface->view, bytes, "text/html", nullptr, surface->challenge_uri.c_str());
    g_bytes_unref(bytes);
    wipe(*page);
    std::fputs("[webview] challenge page shown without its CSP header\n", stderr);
}

void on_download_started(WebKitNetworkSession*, WebKitDownload* download, gpointer data) {
    auto* context = static_cast<Context*>(data);
    Surface* surface = surface_of(*context, webkit_download_get_web_view(download));
    if (surface == nullptr || !surface->challenge_download) {
        WebKitURIRequest* request = webkit_download_get_request(download);
        const char* uri = request != nullptr ? webkit_uri_request_get_uri(request) : nullptr;
        std::fprintf(stderr, "[webview] download blocked %s\n", log_url(uri != nullptr ? uri : "").c_str());
        webkit_download_cancel(download);
        return;
    }
    std::string path = std::string(g_get_user_cache_dir()) + "/nightcap/webview/challenge-XXXXXX";
    const int fd = ::mkstemp(path.data());
    if (fd < 0) {
        webkit_download_cancel(download);
        surface->challenge_download = false;
        load_normally(*surface, "has no private file");
        return;
    }
    ::close(fd);
    auto* challenge = new ChallengeDownload{context, surface, std::move(path)};
    g_object_set_data_full(G_OBJECT(download), "nightcap-challenge", challenge,
                           [](gpointer raw) { delete static_cast<ChallengeDownload*>(raw); });
    g_signal_connect(download, "decide-destination", G_CALLBACK(on_decide_destination), challenge);
    g_signal_connect(download, "received-data", G_CALLBACK(on_received), challenge);
    g_signal_connect(download, "failed", G_CALLBACK(on_failed), challenge);
    g_signal_connect(download, "finished", G_CALLBACK(on_finished), challenge);
}

}

void connect_challenge_downloads(Context& context) {
    g_signal_connect(context.session, "download-started", G_CALLBACK(on_download_started), &context);
}

bool divert_challenge_response(Surface& surface, WebKitPolicyDecision* decision) {
    auto* response = WEBKIT_RESPONSE_POLICY_DECISION(decision);
    if (!webkit_response_policy_decision_is_main_frame_main_resource(response)) return false;
    WebKitURIRequest* request = webkit_response_policy_decision_get_request(response);
    const char* uri = request != nullptr ? webkit_uri_request_get_uri(request) : nullptr;
    if (uri == nullptr || !is_challenge_page(uri)) return false;
    if (surface.skip_next_response) {
        surface.skip_next_response = false;
        return false;
    }
    surface.challenge_download = true;
    surface.challenge_uri = uri;
    webkit_policy_decision_download(decision);
    return true;
}

}
