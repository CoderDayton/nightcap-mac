// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/system_proxy.h"

#include <gio/gio.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace nightcap::network {
namespace {

constexpr char kLookupUri[] = "https://www.roblox.com/";

struct Lookup {
    bool done = false;
    bool timed_out = false;
    bool abandoned = false;
    GCancellable* cancellable = nullptr;
    gchar** proxies = nullptr;
    GError* error = nullptr;
};

void release(Lookup* lookup) {
    if (lookup->proxies != nullptr) g_strfreev(lookup->proxies);
    if (lookup->error != nullptr) g_error_free(lookup->error);
    g_object_unref(lookup->cancellable);
    delete lookup;
}

void on_lookup(GObject* source, GAsyncResult* result, gpointer data) {
    auto* lookup = static_cast<Lookup*>(data);
    lookup->proxies = g_proxy_resolver_lookup_finish(reinterpret_cast<GProxyResolver*>(source), result, &lookup->error);
    lookup->done = true;
    if (lookup->abandoned) release(lookup);
}

gboolean on_timeout(gpointer data) {
    auto* lookup = static_cast<Lookup*>(data);
    lookup->timed_out = true;
    g_cancellable_cancel(lookup->cancellable);
    return G_SOURCE_REMOVE;
}

std::string timeout_message(std::chrono::milliseconds timeout) {
    const long long seconds = std::max<long long>(1, timeout.count() / 1000);
    return "system proxy lookup took over " + std::to_string(seconds) + " s";
}

}

Result<std::optional<Proxy>> resolve_system_proxy(std::chrono::milliseconds timeout) {
    GProxyResolver* resolver = g_proxy_resolver_get_default();
    if (resolver == nullptr || !g_proxy_resolver_is_supported(resolver)) {
        return fail("system proxy resolver is unavailable");
    }
    GMainContext* context = g_main_context_new();
    g_main_context_push_thread_default(context);
    auto* lookup = new Lookup;
    lookup->cancellable = g_cancellable_new();
    const auto milliseconds = static_cast<guint>(std::clamp<long long>(timeout.count(), 0, G_MAXUINT));
    GSource* timer = g_timeout_source_new(milliseconds);
    g_source_set_callback(timer, on_timeout, lookup, nullptr);
    g_source_attach(timer, context);
    g_proxy_resolver_lookup_async(resolver, kLookupUri, lookup->cancellable, on_lookup, lookup);
    while (!lookup->done && !lookup->timed_out) g_main_context_iteration(context, TRUE);
    while (!lookup->done && g_main_context_iteration(context, FALSE)) {
    }
    g_source_destroy(timer);
    g_source_unref(timer);
    g_main_context_pop_thread_default(context);
    g_main_context_unref(context);

    if (!lookup->done) {
        lookup->abandoned = true;
        return fail(timeout_message(timeout));
    }
    std::string message;
    if (lookup->error != nullptr) {
        if (g_error_matches(lookup->error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
            message = timeout_message(timeout);
        } else if (g_error_matches(lookup->error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED)) {
            message = "system proxy resolver is unavailable";
        } else {
            message = std::string("could not resolve system proxy: ") +
                      (lookup->error->message != nullptr ? lookup->error->message : "");
        }
        release(lookup);
        return fail(std::move(message));
    }
    std::vector<std::string> candidates;
    for (gchar** entry = lookup->proxies; entry != nullptr && *entry != nullptr; ++entry) {
        candidates.emplace_back(*entry);
    }
    release(lookup);
    return select_system_proxy(candidates);
}

}
