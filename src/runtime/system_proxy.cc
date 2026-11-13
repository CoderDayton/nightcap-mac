// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/system_proxy.h"

#include <gio/gio.h>

namespace nightcap::runtime {
namespace {

constexpr char kSystemProxyProbeUrl[] = "https://www.roblox.com/";
constexpr guint kLookupTimeoutMs = 3000;

bool IsDirectProxy(const std::string& candidate) { return g_ascii_strcasecmp(candidate.c_str(), "direct://") == 0; }

std::optional<NetworkProxyConfig> ParseCandidate(const std::string& candidate, std::string* error) {
  GUri* uri = g_uri_parse(candidate.c_str(), G_URI_FLAGS_SCHEME_NORMALIZE, nullptr);
  if (uri == nullptr) {
    *error = "system proxy resolver returned an invalid proxy URI";
    return std::nullopt;
  }
  const char* scheme = g_uri_get_scheme(uri);
  const char* host = g_uri_get_host(uri);
  const char* user_info = g_uri_get_userinfo(uri);
  const int port = g_uri_get_port(uri);
  std::optional<NetworkProxyConfig> proxy;
  if (user_info != nullptr && user_info[0] != '\0') {
    *error = "authenticated system proxies are not supported";
  } else if (host == nullptr || port <= 0 || port > 65535) {
    *error = "system proxy has no valid host and port";
  } else {
    proxy = ParseNetworkProxyConfig(host, std::to_string(port), scheme != nullptr ? scheme : "");
    if (!proxy.has_value()) *error = "system proxy must use HTTP, HTTPS, or SOCKS5";
  }
  g_uri_unref(uri);
  return proxy;
}

struct Lookup {
  gchar** proxies = nullptr;
  GError* error = nullptr;
  bool done = false;
};

}

SystemProxyResult SelectSystemProxy(const std::vector<std::string>& candidates) {
  SystemProxyResult result;
  std::string error = "system proxy resolver returned no connection method";
  for (const std::string& candidate : candidates) {
    if (IsDirectProxy(candidate)) return result;
    result.proxy = ParseCandidate(candidate, &error);
    if (result.proxy.has_value()) return result;
  }
  result.error = error;
  return result;
}

SystemProxyResult ResolveSystemProxy() {
  SystemProxyResult result;
  GProxyResolver* resolver = g_proxy_resolver_get_default();
  if (resolver == nullptr || !g_proxy_resolver_is_supported(resolver)) {
    result.error = "system proxy resolver is unavailable";
    return result;
  }
  GMainContext* context = g_main_context_new();
  g_main_context_push_thread_default(context);
  GCancellable* cancellable = g_cancellable_new();
  Lookup lookup;
  g_proxy_resolver_lookup_async(
      resolver, kSystemProxyProbeUrl, cancellable,
      [](GObject* source, GAsyncResult* done, gpointer data) {
        auto* state = static_cast<Lookup*>(data);
        state->proxies = g_proxy_resolver_lookup_finish(G_PROXY_RESOLVER(source), done, &state->error);
        state->done = true;
      },
      &lookup);
  GSource* timeout = g_timeout_source_new(kLookupTimeoutMs);
  g_source_set_callback(
      timeout,
      [](gpointer data) -> gboolean {
        g_cancellable_cancel(G_CANCELLABLE(data));
        return G_SOURCE_REMOVE;
      },
      cancellable, nullptr);
  g_source_attach(timeout, context);
  while (!lookup.done) g_main_context_iteration(context, TRUE);
  g_source_destroy(timeout);
  g_source_unref(timeout);
  g_object_unref(cancellable);
  g_main_context_pop_thread_default(context);
  g_main_context_unref(context);

  if (lookup.proxies == nullptr) {
    if (lookup.error != nullptr && g_error_matches(lookup.error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      result.error = "system proxy lookup took over 3 s";
    } else {
      result.error = lookup.error != nullptr && lookup.error->message != nullptr
                         ? std::string("could not resolve system proxy: ") + lookup.error->message
                         : "could not resolve system proxy";
    }
    if (lookup.error != nullptr) g_error_free(lookup.error);
    return result;
  }
  std::vector<std::string> candidates;
  for (gchar** candidate = lookup.proxies; *candidate != nullptr; ++candidate) candidates.emplace_back(*candidate);
  g_strfreev(lookup.proxies);
  return SelectSystemProxy(candidates);
}

}
