// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/policy.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

#include "helper/challenge_page.h"
#include "helper/session.h"
#include "helper/surface.h"

namespace nightcap::webview {
namespace {

using Clock = NavigationHolds::Clock;

std::string host_token(const char* uri) {
    const auto url = parse_url(uri != nullptr ? uri : "");
    return log_token(url && url->host ? *url->host : std::string_view());
}

std::string scheme_token(const char* uri) {
    const auto url = parse_url(uri != nullptr ? uri : "");
    return log_token(url ? url->scheme : std::string_view());
}

NavigationType type_of(WebKitNavigationType type) {
    switch (type) {
    case WEBKIT_NAVIGATION_TYPE_LINK_CLICKED: return NavigationType::kLinkClicked;
    case WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED: return NavigationType::kFormSubmitted;
    case WEBKIT_NAVIGATION_TYPE_BACK_FORWARD: return NavigationType::kBackForward;
    case WEBKIT_NAVIGATION_TYPE_RELOAD: return NavigationType::kReload;
    case WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED: return NavigationType::kFormResubmitted;
    default: return NavigationType::kOther;
    }
}

std::uint8_t modifiers_of(guint state) {
    std::uint8_t out = 0;
    if ((state & GDK_SHIFT_MASK) != 0) out |= kShift;
    if ((state & GDK_CONTROL_MASK) != 0) out |= kControl;
    if ((state & GDK_ALT_MASK) != 0) out |= kAlt;
    if ((state & (GDK_SUPER_MASK | GDK_META_MASK)) != 0) out |= kSuper;
    return out;
}

void arm_hold_timer(Context& context);

void settle(Context& context, std::uint32_t id, bool allow, const char* reason) {
    const auto found = context.held.find(id);
    if (found == context.held.end()) return;
    auto [decision, host] = std::move(found->second);
    context.held.erase(found);
    if (allow) {
        webkit_policy_decision_use(decision);
    } else {
        webkit_policy_decision_ignore(decision);
    }
    g_object_unref(decision);
    std::fprintf(stderr, "[webview] navigation id=%u host=%s %s%s\n", id, host.c_str(), allow ? "allowed" : "cancelled",
                 reason);
}

gboolean on_hold_timer(gpointer data) {
    auto* context = static_cast<Context*>(data);
    context->hold_timer = 0;
    for (std::uint32_t id : context->holds.expire(Clock::now())) {
        settle(*context, id, true, " by the helper: the client did not answer in time");
    }
    arm_hold_timer(*context);
    return G_SOURCE_REMOVE;
}

void arm_hold_timer(Context& context) {
    if (context.hold_timer != 0) g_source_remove(context.hold_timer);
    context.hold_timer = 0;
    const auto deadline = context.holds.next_deadline();
    if (!deadline) return;
    const auto wait =
        std::chrono::ceil<std::chrono::milliseconds>(std::max(*deadline - Clock::now(), Clock::duration::zero()));
    context.hold_timer = g_timeout_add(static_cast<guint>(wait.count()) + 1, on_hold_timer, &context);
}

bool hold_for_host(Surface& surface, WebKitPolicyDecision* decision, const char* uri, bool new_window,
                   bool always_ask = false) {
    Context& context = *surface.context;
    WebKitNavigationAction* action =
        webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    const auto url = parse_url(uri);
    const std::string_view host = url && url->host ? *url->host : std::string_view();
    const AskInput ask{
        context.host_decides,
        classify_navigation(uri),
        host,
        context.terminating,
        type_of(webkit_navigation_action_get_navigation_type(action)),
        webkit_navigation_action_is_user_gesture(action) != FALSE,
        webkit_navigation_action_is_redirect(action) != FALSE,
        url && url->query && url->query->starts_with("msg0=")};
    if (!always_ask && !asks_host(ask)) return false;
    const std::string shown = host_token(uri);
    const auto id = context.holds.hold(Clock::now());
    if (!id) {
        std::fprintf(stderr, "[webview] %zu navigations already wait for the client; host=%s allowed by the helper\n",
                     NavigationHolds::kMaxHeld, shown.c_str());
        return false;
    }
    const NavigationRequest request{
        ask.type,
        new_window,
        navigation_button(webkit_navigation_action_get_mouse_button(action)),
        modifiers_of(webkit_navigation_action_get_modifiers(action)),
        *id,
        uri};
    if (!context.link.queue({.kind = EventKind::kNavigationRequest, .request = request})) {
        context.holds.release(*id);
        std::fprintf(stderr, "[webview] could not ask the client about host=%s; allowed by the helper\n",
                     shown.c_str());
        return false;
    }
    context.held.emplace(*id, std::pair{WEBKIT_POLICY_DECISION(g_object_ref(decision)), shown});
    arm_hold_timer(context);
    return true;
}

void hand_launch_link(Surface& surface, const char* uri) {
    Context& context = *surface.context;
    const char* page = surface.view != nullptr ? webkit_web_view_get_uri(surface.view) : nullptr;
    const std::string scheme = scheme_token(uri);
    if (context.terminating) return;
    if (page == nullptr || classify_navigation(page) != PageAccess::kPrivileged) {
        std::fprintf(stderr, "[webview] launch link scheme=%s ignored: the page is not on roblox.com (host=%s)\n",
                     scheme.c_str(), host_token(page).c_str());
        return;
    }
    if (context.send({.kind = EventKind::kLaunchLink, .text = uri},
                     "[webview] could not hand the launch link to the client")) {
        std::fprintf(stderr, "[webview] launch link scheme=%s handed to the client\n", scheme.c_str());
    }
}

gboolean on_decide(WebKitWebView*, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, gpointer data) {
    auto& surface = *static_cast<Surface*>(data);
    if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) return divert_challenge_response(surface, decision);
    WebKitNavigationAction* action =
        webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    WebKitURIRequest* request = webkit_navigation_action_get_request(action);
    const char* uri = request != nullptr ? webkit_uri_request_get_uri(request) : nullptr;
    if (uri != nullptr && is_launch_link(uri)) {
        hand_launch_link(surface, uri);
        webkit_policy_decision_ignore(decision);
        return TRUE;
    }
    const Context& context = *surface.context;
    const bool sign_in = uri != nullptr && is_studio_auth_link(uri);
    if (sign_in || (uri != nullptr && context.start.panel && is_studio_message(uri))) {
        const char* page = surface.view != nullptr ? webkit_web_view_get_uri(surface.view) : nullptr;
        // During a redirect WebKit already gives the link itself as the page.
        const bool redirected = sign_in && webkit_navigation_action_is_redirect(action) != FALSE;
        const bool from_roblox = redirected ? surface.page_on_roblox
                                            : page != nullptr && classify_navigation(page) == PageAccess::kPrivileged;
        if (from_roblox && context.host_decides && !context.terminating &&
            hold_for_host(surface, decision, uri, false, true)) {
            surface.sign_in_handed = sign_in;
            return TRUE;
        }
    }
    if (uri == nullptr || classify_navigation(uri) == PageAccess::kBlocked) {
        std::fprintf(stderr, "[webview] navigation blocked scheme=%s host=%s\n", scheme_token(uri).c_str(),
                     host_token(uri).c_str());
        webkit_policy_decision_ignore(decision);
        return TRUE;
    }
    return hold_for_host(surface, decision, uri, type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION);
}

void report_state(Surface& surface, NavigationStage stage) {
    Context& context = *surface.context;
    if (!surface.primary || context.terminating || surface.view == nullptr) return;
    const char* uri = webkit_web_view_get_uri(surface.view);
    NavigationState state{
        stage,
        webkit_web_view_can_go_back(surface.view) != FALSE,
        webkit_web_view_can_go_forward(surface.view) != FALSE,
        {}};
    if (uri != nullptr && classify_navigation(uri) != PageAccess::kBlocked) state.url = uri;
    context.send({.kind = EventKind::kNavigationState, .state = state},
                 "[webview] could not report the navigation state");
}

void query_sign_in(Context& context) { run_cookie_actions(context, context.cookies.cookies_changed()); }

void on_load_changed(WebKitWebView* view, WebKitLoadEvent event, gpointer data) {
    auto& surface = *static_cast<Surface*>(data);
    const char* stage = event == WEBKIT_LOAD_STARTED      ? "started"
                        : event == WEBKIT_LOAD_REDIRECTED ? "redirected"
                        : event == WEBKIT_LOAD_COMMITTED  ? "committed"
                                                          : "finished";
    const char* uri = webkit_web_view_get_uri(view);
    std::fprintf(stderr, "[webview] load stage=%s %s\n", stage, log_url(uri != nullptr ? uri : "").c_str());
    switch (event) {
    case WEBKIT_LOAD_STARTED:
        set_banner(surface, false);
        surface.load_failed = false;
        surface.sign_in_handed = false;
        cancel_retry(surface);
        break;
    case WEBKIT_LOAD_COMMITTED:
        surface.page_on_roblox = uri != nullptr && classify_navigation(uri) == PageAccess::kPrivileged;
        report_state(surface, NavigationStage::kCommitted);
        query_sign_in(*surface.context);
        break;
    case WEBKIT_LOAD_FINISHED:
        surface.skip_next_response = false;
        if (!surface.load_failed) report_state(surface, NavigationStage::kFinished);
        query_sign_in(*surface.context);
        break;
    default: break;
    }
}

bool cancelled(const GError* error) {
    return error != nullptr &&
           ((error->domain == WEBKIT_NETWORK_ERROR && error->code == WEBKIT_NETWORK_ERROR_CANCELLED) ||
            (error->domain == G_IO_ERROR && error->code == G_IO_ERROR_CANCELLED));
}

gboolean on_load_failed(WebKitWebView*, WebKitLoadEvent event, gchar* uri, GError* error, gpointer data) {
    auto& surface = *static_cast<Surface*>(data);
    std::fprintf(stderr, "[webview] load failed stage=%s scheme=%s host=%s domain=%s code=%d\n",
                 event == WEBKIT_LOAD_COMMITTED ? "committed" : "started", scheme_token(uri).c_str(),
                 host_token(uri).c_str(), error != nullptr ? g_quark_to_string(error->domain) : "none",
                 error != nullptr ? error->code : 0);
    if (cancelled(error) || surface.challenge_download) return FALSE;
    surface.load_failed = true;
    // Studio took the link and cancelled the load; told that it failed, it shows an error over the sign-in.
    if (surface.sign_in_handed && uri != nullptr && is_studio_auth_link(uri) &&
        g_error_matches(error, WEBKIT_POLICY_ERROR, WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE)) {
        return FALSE;
    }
    set_banner(surface, true);
    report_state(surface,
                 event == WEBKIT_LOAD_COMMITTED ? NavigationStage::kFailed : NavigationStage::kFailedProvisional);
    return FALSE;
}

gboolean on_tls_failed(WebKitWebView*, gchar* uri, GTlsCertificate*, GTlsCertificateFlags flags, gpointer) {
    std::fprintf(stderr, "[webview] TLS failure scheme=%s host=%s flags=%u\n", scheme_token(uri).c_str(),
                 host_token(uri).c_str(), static_cast<unsigned>(flags));
    return FALSE;
}

void on_web_process_terminated(WebKitWebView*, WebKitWebProcessTerminationReason reason, gpointer data) {
    auto& surface = *static_cast<Surface*>(data);
    const TerminationReason mapped = reason == WEBKIT_WEB_PROCESS_CRASHED ? TerminationReason::kCrashed
                                     : reason == WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT
                                         ? TerminationReason::kMemoryLimit
                                     : reason == WEBKIT_WEB_PROCESS_TERMINATED_BY_API ? TerminationReason::kApi
                                                                                      : TerminationReason::kUnknown;
    constexpr const char* kNames[] = {"crashed", "memory-limit", "api", "unknown"};
    std::fprintf(stderr, "[webview] web process terminated reason=%s\n", kNames[static_cast<int>(mapped)]);
    if (surface.primary && !surface.context->terminating) {
        surface.context->send({.kind = EventKind::kWebProcessTerminated, .reason = mapped},
                              "[webview] could not report the web process termination");
    }
}

constexpr std::size_t kTracedBodyBytes = 1500;

bool retryable(const GError* error) {
    return error != nullptr && ((error->domain == G_TLS_ERROR && error->code == G_TLS_ERROR_NOT_TLS) ||
                                (error->domain == G_IO_ERROR &&
                                 (error->code == G_IO_ERROR_CONNECTION_CLOSED || error->code == G_IO_ERROR_TIMED_OUT)));
}

gboolean on_retry(gpointer data) {
    auto& surface = *static_cast<Surface*>(data);
    surface.retry_timer = 0;
    if (surface.view != nullptr && !surface.context->terminating) webkit_web_view_reload_bypass_cache(surface.view);
    return G_SOURCE_REMOVE;
}

void on_resource_failed(WebKitWebResource* resource, GError* error, gpointer data) {
    auto& surface = *static_cast<Surface*>(data);
    const char* uri = webkit_web_resource_get_uri(resource);
    std::fprintf(stderr, "[webview] resource failed host=%s domain=%s code=%d\n", host_token(uri).c_str(),
                 error != nullptr ? g_quark_to_string(error->domain) : "none", error != nullptr ? error->code : 0);
    if (cancelled(error) || uri == nullptr || !is_essential_resource(uri) || surface.view == nullptr) return;
    if (retryable(error) && retries_interrupted_resource(uri) && !surface.retried && !surface.context->terminating) {
        surface.retried = true;
        std::fputs("[webview] interrupted page resource; retrying page once\n", stderr);
        cancel_retry(surface);
        surface.retry_timer = g_timeout_add(500, on_retry, &surface);
        return;
    }
    set_banner(surface, true);
}

void collect_set_cookie(const char* name, const char* value, gpointer data) {
    if (g_ascii_strcasecmp(name, "Set-Cookie") != 0 || value == nullptr) return;
    const std::string_view text(value);
    *static_cast<std::string*>(data) += " set-cookie=" + log_token(text.substr(0, text.find('=')));
}

void on_body(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<std::string> label(static_cast<std::string*>(data));
    gsize length = 0;
    guchar* bytes = webkit_web_resource_get_data_finish(WEBKIT_WEB_RESOURCE(source), result, &length, nullptr);
    if (bytes == nullptr) return;
    std::string body(reinterpret_cast<const char*>(bytes), std::min<gsize>(length, kTracedBodyBytes));
    g_free(bytes);
    std::replace(body.begin(), body.end(), '\n', ' ');
    std::replace(body.begin(), body.end(), '\r', ' ');
    std::fprintf(stderr, "[webview-trace] body %s bytes=%zu %s\n", label->c_str(), static_cast<std::size_t>(length),
                 body.c_str());
}

bool traces_body(const char* uri) {
    const auto url = parse_url(uri != nullptr ? uri : "");
    if (!url || !url->host) return false;
    const std::string_view host = *url->host;
    for (std::string_view needle : {"px-cloud", "perimeterx", "px-cdn"}) {
        if (host.find(needle) != std::string_view::npos) return true;
    }
    return url->path.find("challenge") != std::string_view::npos || url->path.find("captcha") != std::string_view::npos;
}

void on_resource_finished(WebKitWebResource* resource, gpointer data) {
    auto& surface = *static_cast<Surface*>(data);
    const Context& context = *surface.context;
    WebKitURIResponse* response = webkit_web_resource_get_response(resource);
    const char* uri = webkit_web_resource_get_uri(resource);
    if (response == nullptr || uri == nullptr) return;
    const guint status = webkit_uri_response_get_status_code(response);
    if (context.environment.trace) {
        std::string cookies;
        if (SoupMessageHeaders* headers = webkit_uri_response_get_http_headers(response)) {
            soup_message_headers_foreach(headers, collect_set_cookie, &cookies);
        }
        std::fprintf(stderr, "[webview-trace] response status=%u host=%s path=%s%s\n", status, host_token(uri).c_str(),
                     log_path(uri).c_str(), cookies.c_str());
        if (context.environment.trace_bodies && traces_body(uri)) {
            webkit_web_resource_get_data(resource, nullptr, on_body, new std::string(host_token(uri) + log_path(uri)));
        }
    }
    if (status < 400) return;
    std::fprintf(stderr, "[webview] resource HTTP error host=%s path=%s status=%u\n", host_token(uri).c_str(),
                 log_path(uri).c_str(), status);
    if (http_error_hides_page(uri)) set_banner(surface, true);
}

void on_resource_started(WebKitWebView*, WebKitWebResource* resource, WebKitURIRequest* request, gpointer data) {
    auto* surface = static_cast<Surface*>(data);
    if (surface->context->environment.trace && request != nullptr) {
        const char* uri = webkit_uri_request_get_uri(request);
        const char* method = webkit_uri_request_get_http_method(request);
        std::fprintf(stderr, "[webview-trace] request %s host=%s path=%s\n",
                     log_token(method != nullptr ? method : "").c_str(), host_token(uri).c_str(),
                     log_path(uri != nullptr ? uri : "").c_str());
    }
    g_signal_connect(resource, "failed", G_CALLBACK(on_resource_failed), surface);
    g_signal_connect(resource, "finished", G_CALLBACK(on_resource_finished), surface);
}

}

void connect_policy(Surface& surface) {
    g_signal_connect(surface.view, "decide-policy", G_CALLBACK(on_decide), &surface);
    g_signal_connect(surface.view, "resource-load-started", G_CALLBACK(on_resource_started), &surface);
    g_signal_connect(surface.view, "load-changed", G_CALLBACK(on_load_changed), &surface);
    g_signal_connect(surface.view, "load-failed", G_CALLBACK(on_load_failed), &surface);
    g_signal_connect(surface.view, "load-failed-with-tls-errors", G_CALLBACK(on_tls_failed), &surface);
    g_signal_connect(surface.view, "web-process-terminated", G_CALLBACK(on_web_process_terminated), &surface);
}

void answer_navigation(Context& context, const Decision& decision) {
    const NavigationHolds::Answer answer = context.holds.answer(decision);
    switch (answer.outcome) {
    case NavigationHolds::Outcome::kAnswered: settle(context, answer.id, answer.allow, " by the client"); break;
    case NavigationHolds::Outcome::kLate:
        std::fprintf(stderr, "[webview] the client's %s for navigation id=%u came after the helper had let it go on\n",
                     answer.allow ? "allow" : "cancel", answer.id);
        break;
    case NavigationHolds::Outcome::kUnknown:
        std::fprintf(stderr, "[webview] navigation answer for unknown id=%u ignored\n", answer.id);
        break;
    }
    arm_hold_timer(context);
}

void cancel_held_navigations(Context& context) {
    for (std::uint32_t id : context.holds.cancel_all()) settle(context, id, false, " as the helper closed");
    if (context.hold_timer != 0) g_source_remove(context.hold_timer);
    context.hold_timer = 0;
}

}
