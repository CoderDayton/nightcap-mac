// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

// The WebKitGTK process behind the client's WKWebView.

#include <fcntl.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <webkit/webkit.h>

#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/wayland/gdkwayland.h>
#endif

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "nightcap/network/proxy.h"
#include "nightcap/runtime/webview_helper_launcher.h"
#include "webview/webview_helper_policy.h"

namespace {

constexpr std::size_t kMaximumRequestBytes =
    nightcap::runtime::kMaximumWebViewUrlBytes + 64;
constexpr std::size_t kMaximumQueuedHybridEvents = 64;
constexpr std::size_t kMaximumQueuedHybridBytes = 1024 * 1024;
constexpr std::size_t kMaximumPendingCookies = 64;
constexpr std::size_t kMaximumHeldNavigations = 16;
constexpr guint kNavigationAnswerSeconds = 5;

using nightcap::webview::BoundedLogToken;
using nightcap::webview::BuildCallbackScript;
using nightcap::webview::CaptchaEvent;
using nightcap::webview::CaptchaEventName;
using nightcap::webview::CaptchaEventType;
using nightcap::webview::EvaluateNavigationUri;
using nightcap::webview::ExtractRobloxWkHybridCommand;
using nightcap::webview::HttpErrorHidesPage;
using nightcap::webview::IsEssentialWebResource;
using nightcap::webview::UriPathForLog;
using nightcap::webview::ParseCaptchaEvent;
using nightcap::webview::UriPolicyResult;

enum class PendingRobloxCookieOperation {
  kNone,
  kRetainPersistent,
  kSet,
  kClear,
};

struct HeldNavigation {
  WebKitPolicyDecision* decision = nullptr;
  guint timeout = 0;
  std::string host;
};

struct AppState {
  std::unordered_map<std::uint32_t, HeldNavigation> held_navigations;
  std::deque<std::uint32_t> expired_navigations;
  std::uint32_t last_navigation_id = 0;
  bool host_decides_navigation = false;
  GtkApplication* application = nullptr;
  WebKitNetworkSession* network_session = nullptr;
  std::optional<nightcap::network::Proxy> proxy;
  std::string initial_url;
  std::string pending_navigation_url;
  std::string pending_roblox_cookie;
  std::string last_reported_roblox_cookie;
  std::deque<std::string> pending_hybrid_packets;
  // The host's other roblox.com cookies, to set (true) or delete.
  std::deque<std::pair<bool, nightcap::runtime::WebViewCookie>> pending_cookies;
  unsigned int cookie_changes_in_flight = 0;
  std::size_t pending_hybrid_bytes = 0;
  GWeakRef primary_web_view;
  GWeakRef primary_window;
  guint termination_source = 0;
  guint control_source = 0;
  guint hybrid_write_source = 0;
  uint64_t cookie_generation = 0;
  PendingRobloxCookieOperation pending_cookie_operation =
      PendingRobloxCookieOperation::kNone;
  bool back_navigation_disabled = false;
  bool show_domain_as_title = false;
  bool startup_failed = false;
  bool terminating = false;
  bool cookie_sync_received = false;
  bool cookie_install_in_flight = false;
  bool initial_load_started = false;
  bool disable_hardware_acceleration = false;
};

struct CookieInstallContext {
  AppState* state = nullptr;
  uint64_t generation = 0;
};

struct SurfaceState {
  explicit SurfaceState(AppState* app_state, GtkWindow* surface_window,
                        bool primary_surface)
      : app(app_state), primary(primary_surface) {
    g_weak_ref_init(&window, G_OBJECT(surface_window));
  }

  ~SurfaceState() {
    if (retry_source != 0) g_source_remove(retry_source);
    g_weak_ref_clear(&window);
  }

  AppState* app = nullptr;
  GWeakRef window;
  bool primary = false;
  guint retry_source = 0;
  unsigned int resource_retries = 0;
  bool load_failed = false;
  bool challenge_download = false;
  bool skip_next_response = false;
};

// A solved challenge stays open: the host forwards the event to Roblox, and
// Roblox or the host closes the window after Roblox has received it.
struct CallbackConfirmation {
  CaptchaEventType type = CaptchaEventType::kShown;
};

void BeginTermination(AppState* state, const char* reason);
void SettleAllNavigations(AppState* state);
void ApplyPendingRobloxCookie(AppState* state);
void ApplyPendingCookies(AppState* state);
bool QueueHelperEvent(AppState* state,
                      nightcap::runtime::WebViewHelperEventType type,
                      std::string_view command);
void RequestRobloxCookie(AppState* state);
void OnCookiesChanged(WebKitCookieManager* manager, gpointer user_data);
void OnDownloadStarted(WebKitNetworkSession*, WebKitDownload* download, gpointer);

void ClearSensitiveString(std::string* value) {
  volatile char* bytes = value->empty() ? nullptr : value->data();
  for (std::size_t index = 0; index < value->size(); ++index) {
    bytes[index] = '\0';
  }
  value->clear();
}

bool ConfigureSandboxForHost() {
  // Linuxulator presents itself as Linux, but its kernel version identifies
  // FreeBSD. A missing/unreadable procfs must not disable the sandbox on Linux.
  std::array<char, 512> version{};
  std::ifstream version_file("/proc/version", std::ios::binary);
  version_file.read(version.data(), version.size());
  constexpr char kSandboxOverride[] =
      "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS";
  if (!nightcap::webview::ShouldDisableWebKitSandbox(
          std::string_view(version.data(),
                           static_cast<std::size_t>(version_file.gcount())),
          std::getenv(kSandboxOverride))) {
    return true;
  }
  if (setenv(kSandboxOverride, "1", 0) != 0) {
    std::cerr << "[webview] could not configure Linuxulator sandbox: "
              << std::strerror(errno) << '\n';
    return false;
  }
  std::cerr << "[webview] FreeBSD Linuxulator detected; WebKit sandbox disabled "
               "because Bubblewrap requires Linux kernel support\n";
  return true;
}

bool ReadRequest(std::string *request) {
  request->clear();
  char buffer[1024];
  while (true) {
    const ssize_t count = read(STDIN_FILENO, buffer, sizeof(buffer));
    if (count < 0) {
      if (errno == EINTR) {
        continue;
      }
      return false;
    }
    if (count == 0) {
      return true;
    }
    if (request->size() + static_cast<std::size_t>(count) >
        kMaximumRequestBytes) {
      return false;
    }
    request->append(buffer, static_cast<std::size_t>(count));
  }
}

bool PrepareControlChannel() {
  int socket_type = 0;
  socklen_t socket_type_size = sizeof(socket_type);
  if (getsockopt(nightcap::runtime::kWebViewHelperControlDescriptor, SOL_SOCKET,
                 SO_TYPE, &socket_type, &socket_type_size) != 0 ||
      socket_type != SOCK_SEQPACKET) {
    return false;
  }
  const int flags =
      fcntl(nightcap::runtime::kWebViewHelperControlDescriptor, F_GETFL);
  const int descriptor_flags =
      fcntl(nightcap::runtime::kWebViewHelperControlDescriptor, F_GETFD);
  return flags >= 0 && descriptor_flags >= 0 &&
         fcntl(nightcap::runtime::kWebViewHelperControlDescriptor, F_SETFL,
               flags | O_NONBLOCK) == 0 &&
         fcntl(nightcap::runtime::kWebViewHelperControlDescriptor, F_SETFD,
               descriptor_flags | FD_CLOEXEC) == 0;
}

const char* LoadEventName(WebKitLoadEvent event) {
  switch (event) {
    case WEBKIT_LOAD_STARTED:
      return "started";
    case WEBKIT_LOAD_REDIRECTED:
      return "redirected";
    case WEBKIT_LOAD_COMMITTED:
      return "committed";
    case WEBKIT_LOAD_FINISHED:
      return "finished";
  }
  return "unknown";
}

const char* ProcessTerminationName(WebKitWebProcessTerminationReason reason) {
  switch (reason) {
    case WEBKIT_WEB_PROCESS_CRASHED:
      return "crashed";
    case WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT:
      return "memory-limit";
    case WEBKIT_WEB_PROCESS_TERMINATED_BY_API:
      return "api";
  }
  return "unknown";
}

bool EnsurePrivateDirectory(const char* path) {
  if (g_mkdir_with_parents(path, 0700) != 0) {
    return false;
  }
  struct stat status = {};
  if (lstat(path, &status) != 0 || !S_ISDIR(status.st_mode) ||
      S_ISLNK(status.st_mode)) {
    errno = ENOTDIR;
    return false;
  }
  return g_chmod(path, 0700) == 0;
}

bool InitializeNetworkSession(AppState* state) {
  gchar* data_directory =
      g_build_filename(g_get_user_data_dir(), "nightcap", "webview", nullptr);
  gchar* cache_directory =
      g_build_filename(g_get_user_cache_dir(), "nightcap", "webview", nullptr);
  if (data_directory == nullptr || cache_directory == nullptr ||
      !EnsurePrivateDirectory(data_directory) ||
      !EnsurePrivateDirectory(cache_directory)) {
    std::cerr << "[webview] cannot create private XDG WebKit storage: "
              << std::strerror(errno) << '\n';
    g_free(data_directory);
    g_free(cache_directory);
    return false;
  }

  state->network_session =
      webkit_network_session_new(data_directory, cache_directory);
  g_free(data_directory);
  g_free(cache_directory);
  if (state->network_session == nullptr) {
    return false;
  }

  const char* system_proxy = std::getenv("NIGHTCAP_USE_SYSTEM_PROXY");
  const bool use_system_proxy =
      system_proxy != nullptr && system_proxy[0] != '\0' &&
      std::string_view(system_proxy) != "0";
  state->proxy = nightcap::network::proxy_from_environment(
      nightcap::runtime::ProcessEnvironment());
  if (state->proxy.has_value()) {
    const auto& proxy = *state->proxy;
    const auto webkit_url = [&proxy](nightcap::network::Credentials credentials) {
      std::string url = nightcap::network::proxy_url(proxy, credentials);
      if (proxy.scheme == nightcap::network::ProxyScheme::kSocks5h) {
        url.replace(0, nightcap::network::scheme_name(proxy.scheme).size(), "socks5");
      }
      return url;
    };
    const std::string proxy_url = webkit_url(nightcap::network::Credentials::kInclude);
    WebKitNetworkProxySettings* settings =
        webkit_network_proxy_settings_new(proxy_url.c_str(), nullptr);
    if (settings == nullptr) {
      g_object_unref(state->network_session);
      state->network_session = nullptr;
      return false;
    }
    webkit_network_session_set_proxy_settings(
        state->network_session, WEBKIT_NETWORK_PROXY_MODE_CUSTOM, settings);
    webkit_network_proxy_settings_free(settings);
    std::cerr << "[webview] "
              << (use_system_proxy ? "normalized system" : "configured")
              << " proxy applied: "
              << webkit_url(nightcap::network::Credentials::kOmit) << '\n';
  }

  WebKitCookieManager* cookies =
      webkit_network_session_get_cookie_manager(state->network_session);
  gchar* cookie_file = g_build_filename(g_get_user_data_dir(), "nightcap", "webview", "cookies.sqlite", nullptr);
  webkit_cookie_manager_set_persistent_storage(cookies, cookie_file, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
  g_free(cookie_file);
  webkit_cookie_manager_set_accept_policy(cookies,
                                          WEBKIT_COOKIE_POLICY_ACCEPT_ALWAYS);
  g_signal_connect(cookies, "changed", G_CALLBACK(OnCookiesChanged), state);
  g_signal_connect(state->network_session, "download-started", G_CALLBACK(OnDownloadStarted), nullptr);

  // Roblox login and CAPTCHA providers use third-party cookies. TLS failures
  // remain fail-closed at the network layer.
  webkit_network_session_set_itp_enabled(state->network_session, FALSE);
  webkit_network_session_set_persistent_credential_storage_enabled(
      state->network_session, FALSE);
  webkit_network_session_set_tls_errors_policy(state->network_session,
                                               WEBKIT_TLS_ERRORS_POLICY_FAIL);
  std::cerr << "[webview] network session ready; cookies are kept, the sign-in is not\n";
  return true;
}

bool IsCookieOctet(unsigned char byte) {
  return byte == 0x21 || (byte >= 0x23 && byte <= 0x2b) ||
         (byte >= 0x2d && byte <= 0x3a) || (byte >= 0x3c && byte <= 0x5b) ||
         (byte >= 0x5d && byte <= 0x7e);
}

bool IsRobloxCookieDomain(const char* domain) {
  if (domain == nullptr) {
    return false;
  }
  const std::string_view value(domain);
  return value == ".roblox.com" || value == "roblox.com" ||
         value == "www.roblox.com";
}

void FinishRobloxCookieQuery(GObject* source, GAsyncResult* result,
                             gpointer user_data) {
  auto* state = static_cast<AppState*>(user_data);
  GError* error = nullptr;
  GList* cookies = webkit_cookie_manager_get_cookies_finish(
      WEBKIT_COOKIE_MANAGER(source), result, &error);

  std::string candidate;
  SoupCookie* stored_sign_in = nullptr;
  if (error == nullptr) {
    for (GList* item = cookies; item != nullptr; item = item->next) {
      auto* cookie = static_cast<SoupCookie*>(item->data);
      const char* name = soup_cookie_get_name(cookie);
      const char* value = soup_cookie_get_value(cookie);
      const char* path = soup_cookie_get_path(cookie);
      if (name == nullptr || std::string_view(name) != ".ROBLOSECURITY" ||
          value == nullptr || path == nullptr ||
          std::string_view(path) != "/" ||
          !IsRobloxCookieDomain(soup_cookie_get_domain(cookie)) ||
          !soup_cookie_get_secure(cookie) ||
          !soup_cookie_get_http_only(cookie)) {
        continue;
      }
      const std::size_t size =
          strnlen(value, nightcap::runtime::kMaximumWebViewCookieBytes + 1);
      if (size == 0 || size > nightcap::runtime::kMaximumWebViewCookieBytes ||
          !std::all_of(value, value + size, [](char byte) {
            return IsCookieOctet(static_cast<unsigned char>(byte));
          })) {
        continue;
      }
      candidate.assign(value, size);
      if (soup_cookie_get_expires(cookie) != nullptr) stored_sign_in = soup_cookie_copy(cookie);
      break;
    }
  }
  for (GList* item = cookies; item != nullptr; item = item->next) {
    soup_cookie_free(static_cast<SoupCookie*>(item->data));
  }
  g_list_free(cookies);
  g_clear_error(&error);
  if (stored_sign_in != nullptr) {
    soup_cookie_set_max_age(stored_sign_in, -1);
    webkit_cookie_manager_add_cookie(WEBKIT_COOKIE_MANAGER(source), stored_sign_in, nullptr, nullptr, nullptr);
    soup_cookie_free(stored_sign_in);
  }

  if (!candidate.empty() && candidate != state->last_reported_roblox_cookie) {
    if (QueueHelperEvent(
            state, nightcap::runtime::WebViewHelperEventType::kRobloxCookie,
            candidate)) {
      ClearSensitiveString(&state->last_reported_roblox_cookie);
      state->last_reported_roblox_cookie = candidate;
      std::cerr << "[webview] browser sign-in session captured\n";
    } else {
      std::cerr << "[webview] could not forward browser sign-in session\n";
    }
  }
  ClearSensitiveString(&candidate);
}

void RequestRobloxCookie(AppState* state) {
  if (state->network_session == nullptr || state->terminating) {
    return;
  }
  WebKitCookieManager* manager =
      webkit_network_session_get_cookie_manager(state->network_session);
  webkit_cookie_manager_get_cookies(manager, "https://www.roblox.com/", nullptr,
                                    FinishRobloxCookieQuery, state);
}

void OnCookiesChanged(WebKitCookieManager*, gpointer user_data) {
  RequestRobloxCookie(static_cast<AppState*>(user_data));
}

void StartInitialLoad(AppState* state) {
  if (!state->cookie_sync_received || state->cookie_install_in_flight ||
      state->cookie_changes_in_flight != 0) {
    return;
  }
  auto* web_view_object =
      static_cast<GObject*>(g_weak_ref_get(&state->primary_web_view));
  if (web_view_object == nullptr) {
    return;
  }
  std::string* target = !state->pending_navigation_url.empty()
                            ? &state->pending_navigation_url
                            : &state->initial_url;
  if (!target->empty()) {
    state->initial_load_started = true;
    webkit_web_view_load_uri(WEBKIT_WEB_VIEW(web_view_object), target->c_str());
    ClearSensitiveString(target);
  }
  g_object_unref(web_view_object);
}

void FinishRobloxCookieInstall(GObject* source, GAsyncResult* result,
                               gpointer user_data) {
  std::unique_ptr<CookieInstallContext> context(
      static_cast<CookieInstallContext*>(user_data));
  AppState* state = context->state;
  GError* error = nullptr;
  const bool installed = webkit_cookie_manager_add_cookie_finish(
      WEBKIT_COOKIE_MANAGER(source), result, &error);
  state->cookie_install_in_flight = false;
  if (context->generation != state->cookie_generation) {
    g_clear_error(&error);
    ApplyPendingRobloxCookie(state);
    return;
  }
  if (!installed) {
    std::cerr << "[webview] Roblox cookie installation failed\n";
    g_clear_error(&error);
    BeginTermination(state, "cookie installation failed");
    return;
  }
  state->pending_cookie_operation = PendingRobloxCookieOperation::kNone;
  std::cerr << "[webview] Roblox cookie installed before navigation\n";
  StartInitialLoad(state);
}

void FinishRobloxCookieDelete(GObject* source, GAsyncResult* result,
                              gpointer user_data) {
  std::unique_ptr<CookieInstallContext> context(
      static_cast<CookieInstallContext*>(user_data));
  AppState* state = context->state;
  GError* error = nullptr;
  const bool deleted = webkit_cookie_manager_delete_cookie_finish(
      WEBKIT_COOKIE_MANAGER(source), result, &error);
  state->cookie_install_in_flight = false;
  if (context->generation != state->cookie_generation) {
    g_clear_error(&error);
    ApplyPendingRobloxCookie(state);
    return;
  }
  if (!deleted) {
    std::cerr << "[webview] stale Roblox cookie deletion failed\n";
    g_clear_error(&error);
    BeginTermination(state, "cookie deletion failed");
    return;
  }
  state->pending_cookie_operation = PendingRobloxCookieOperation::kNone;
  std::cerr << "[webview] Roblox cookie deleted before navigation\n";
  StartInitialLoad(state);
}

void ApplyPendingRobloxCookie(AppState* state) {
  if (!state->cookie_sync_received || state->network_session == nullptr ||
      state->cookie_install_in_flight) {
    return;
  }
  if (state->pending_cookie_operation ==
      PendingRobloxCookieOperation::kRetainPersistent) {
    state->pending_cookie_operation = PendingRobloxCookieOperation::kNone;
    std::cerr << "[webview] Roblox cookies retained before guest "
                 "navigation\n";
    StartInitialLoad(state);
    return;
  }
  if (state->pending_cookie_operation == PendingRobloxCookieOperation::kNone) {
    return;
  }
  if (state->pending_cookie_operation == PendingRobloxCookieOperation::kClear) {
    SoupCookie* stale_cookie =
        soup_cookie_new(".ROBLOSECURITY", "", ".roblox.com", "/", -1);
    if (stale_cookie == nullptr) {
      BeginTermination(state, "cookie deletion setup failed");
      return;
    }
    WebKitCookieManager* manager =
        webkit_network_session_get_cookie_manager(state->network_session);
    state->cookie_install_in_flight = true;
    auto* context = new CookieInstallContext{state, state->cookie_generation};
    webkit_cookie_manager_delete_cookie(manager, stale_cookie, nullptr,
                                        FinishRobloxCookieDelete, context);
    soup_cookie_free(stale_cookie);
    return;
  }
  if (state->pending_cookie_operation != PendingRobloxCookieOperation::kSet ||
      state->pending_roblox_cookie.empty()) {
    BeginTermination(state, "cookie synchronization state is invalid");
    return;
  }
  SoupCookie* cookie =
      soup_cookie_new(".ROBLOSECURITY", state->pending_roblox_cookie.c_str(),
                      ".roblox.com", "/", -1);
  if (cookie == nullptr) {
    BeginTermination(state, "cookie construction failed");
    return;
  }
  soup_cookie_set_secure(cookie, TRUE);
  soup_cookie_set_http_only(cookie, TRUE);
  soup_cookie_set_same_site_policy(cookie, SOUP_SAME_SITE_POLICY_LAX);
  WebKitCookieManager* manager =
      webkit_network_session_get_cookie_manager(state->network_session);
  state->cookie_install_in_flight = true;
  auto* context = new CookieInstallContext{state, state->cookie_generation};
  webkit_cookie_manager_add_cookie(manager, cookie, nullptr,
                                   FinishRobloxCookieInstall, context);
  soup_cookie_free(cookie);
  ClearSensitiveString(&state->pending_roblox_cookie);
}

struct CookieChange {
  AppState* state = nullptr;
  bool set = false;
};

void FinishCookieChange(GObject* source, GAsyncResult* result,
                        gpointer user_data) {
  std::unique_ptr<CookieChange> change(static_cast<CookieChange*>(user_data));
  GError* error = nullptr;
  const bool done =
      change->set ? webkit_cookie_manager_add_cookie_finish(
                        WEBKIT_COOKIE_MANAGER(source), result, &error)
                  : webkit_cookie_manager_delete_cookie_finish(
                        WEBKIT_COOKIE_MANAGER(source), result, &error);
  if (!done) {
    std::cerr << "[webview] page cookie "
              << (change->set ? "installation" : "deletion") << " failed\n";
  }
  g_clear_error(&error);
  --change->state->cookie_changes_in_flight;
  StartInitialLoad(change->state);
}

void ApplyPendingCookies(AppState* state) {
  if (state->network_session == nullptr) {
    return;
  }
  WebKitCookieManager* manager =
      webkit_network_session_get_cookie_manager(state->network_session);
  while (!state->pending_cookies.empty()) {
    auto [set, cookie] = std::move(state->pending_cookies.front());
    state->pending_cookies.pop_front();
    SoupCookie* soup = soup_cookie_new(
        cookie.name.c_str(), cookie.value.c_str(), cookie.domain.c_str(),
        cookie.path.c_str(), static_cast<int>(cookie.max_age));
    if (soup == nullptr) {
      std::cerr << "[webview] page cookie construction failed\n";
      continue;
    }
    soup_cookie_set_secure(soup, cookie.secure);
    ++state->cookie_changes_in_flight;
    auto* change = new CookieChange{state, set};
    if (set) {
      webkit_cookie_manager_add_cookie(manager, soup, nullptr,
                                       FinishCookieChange, change);
    } else {
      webkit_cookie_manager_delete_cookie(manager, soup, nullptr,
                                          FinishCookieChange, change);
    }
    soup_cookie_free(soup);
  }
}

void BeginTermination(AppState* state, const char* reason) {
  if (state->terminating || state->application == nullptr) {
    return;
  }
  state->terminating = true;
  std::cerr << "[webview] " << reason << "; closing WebKit surfaces\n";
  SettleAllNavigations(state);

  GList* windows = g_list_copy(gtk_application_get_windows(state->application));
  for (GList* item = windows; item != nullptr; item = item->next) {
    g_object_ref(item->data);
  }
  for (GList* item = windows; item != nullptr; item = item->next) {
    gtk_window_destroy(GTK_WINDOW(item->data));
  }
  g_list_free_full(windows, g_object_unref);
  g_application_quit(G_APPLICATION(state->application));
}

gboolean OnTerminationSignal(gpointer user_data) {
  auto* state = static_cast<AppState*>(user_data);
  state->termination_source = 0;
  BeginTermination(state, "SIGTERM received");
  return G_SOURCE_REMOVE;
}

void FinishCallbackConfirmation(GObject* source_object, GAsyncResult* result,
                                gpointer user_data) {
  auto* confirmation = static_cast<CallbackConfirmation*>(user_data);
  GError* error = nullptr;
  JSCValue* value = webkit_web_view_evaluate_javascript_finish(
      WEBKIT_WEB_VIEW(source_object), result, &error);
  const bool confirmed = error == nullptr && value != nullptr &&
                         jsc_value_is_boolean(value) &&
                         jsc_value_to_boolean(value);
  if (error != nullptr) {
    std::cerr << "[webview] hybrid callback failed feature="
              << CaptchaEventName(confirmation->type) << " domain="
              << BoundedLogToken(g_quark_to_string(error->domain), "unknown")
              << " code=" << error->code << '\n';
    g_error_free(error);
  } else {
    std::cerr << "[webview] hybrid callback feature="
              << CaptchaEventName(confirmation->type)
              << " confirmed=" << (confirmed ? "yes" : "no") << '\n';
  }
  if (value != nullptr) {
    g_object_unref(value);
  }
  delete confirmation;
}

void HandleHybridCommand(WebKitUserContentManager* manager,
                         SurfaceState* surface, std::string_view command) {
  CaptchaEvent event;
  if (!ParseCaptchaEvent(command, &event)) {
    return;
  }
  std::cerr << "[webview] hybrid event feature=" << CaptchaEventName(event.type)
            << " callback=" << (event.callback_id.empty() ? "missing" : "yes")
            << '\n';
  if (event.callback_id.empty()) {
    std::cerr << "[webview] hybrid callback not confirmed feature="
              << CaptchaEventName(event.type) << " reason=missing-id\n";
    return;
  }

  auto* window_object = static_cast<GObject*>(g_weak_ref_get(&surface->window));
  if (window_object == nullptr) {
    return;
  }
  g_object_unref(window_object);
  auto* confirmation = new CallbackConfirmation{event.type};
  const std::string script = BuildCallbackScript(event.callback_id);
  WebKitWebView* web_view = WEBKIT_WEB_VIEW(
      g_object_get_data(G_OBJECT(manager), "nightcap-web-view"));
  if (web_view == nullptr) {
    delete confirmation;
    return;
  }
  webkit_web_view_evaluate_javascript(
      web_view, script.data(), static_cast<gssize>(script.size()), nullptr,
      nullptr, nullptr, FinishCallbackConfirmation, confirmation);
}

gboolean FlushHybridEvents(gint descriptor, GIOCondition condition,
                           gpointer user_data) {
  auto* state = static_cast<AppState*>(user_data);
  if ((condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) != 0) {
    BeginTermination(state, "hybrid channel disconnected");
    state->hybrid_write_source = 0;
    return G_SOURCE_REMOVE;
  }
  while (!state->pending_hybrid_packets.empty()) {
    const std::string& packet = state->pending_hybrid_packets.front();
    const std::size_t packet_size = packet.size();
    ssize_t count = -1;
    do {
      count = send(descriptor, packet.data(), packet.size(),
                   MSG_DONTWAIT | MSG_NOSIGNAL | MSG_EOR);
    } while (count < 0 && errno == EINTR);
    if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return G_SOURCE_CONTINUE;
    }
    state->pending_hybrid_bytes -= packet_size;
    ClearSensitiveString(&state->pending_hybrid_packets.front());
    state->pending_hybrid_packets.pop_front();
    if (count != static_cast<ssize_t>(packet_size)) {
      BeginTermination(state, "hybrid channel write failed");
      state->hybrid_write_source = 0;
      return G_SOURCE_REMOVE;
    }
  }
  state->hybrid_write_source = 0;
  return G_SOURCE_REMOVE;
}

bool QueueHelperEvent(AppState* state,
                      nightcap::runtime::WebViewHelperEventType type,
                      std::string_view command) {
  std::string packet;
  if (!nightcap::runtime::EncodeWebViewHelperEventPacket(type, command,
                                                         &packet)) {
    return false;
  }
  if (state->pending_hybrid_packets.size() >= kMaximumQueuedHybridEvents ||
      packet.size() > kMaximumQueuedHybridBytes - state->pending_hybrid_bytes) {
    ClearSensitiveString(&packet);
    return false;
  }
  state->pending_hybrid_bytes += packet.size();
  state->pending_hybrid_packets.push_back(std::move(packet));
  if (state->hybrid_write_source == 0) {
    state->hybrid_write_source = g_unix_fd_add(
        nightcap::runtime::kWebViewHelperControlDescriptor,
        static_cast<GIOCondition>(G_IO_OUT | G_IO_HUP | G_IO_ERR | G_IO_NVAL),
        FlushHybridEvents, state);
  }
  return state->hybrid_write_source != 0;
}

bool ForwardHybridEvent(AppState* state,
                        nightcap::runtime::WebViewHelperEventType type,
                        std::string_view command) {
  return QueueHelperEvent(state, type, command);
}

bool IsPrivilegedBridgeAllowed(WebKitUserContentManager* manager) {
  auto* web_view = static_cast<WebKitWebView*>(
      g_object_get_data(G_OBJECT(manager), "nightcap-web-view"));
  return web_view != nullptr &&
         EvaluateNavigationUri(webkit_web_view_get_uri(web_view))
             .privileged_bridge_allowed;
}

void OnRobloxWkHybridMessage(WebKitUserContentManager* manager, JSCValue* value,
                             gpointer user_data) {
  if (!IsPrivilegedBridgeAllowed(manager)) {
    std::cerr << "[webview] rejected RobloxWKHybrid from untrusted origin\n";
    return;
  }
  std::string command;
  if (!ExtractRobloxWkHybridCommand(value, &command)) {
    std::cerr << "[webview] rejected RobloxWKHybrid command envelope\n";
    return;
  }
  auto* surface = static_cast<SurfaceState*>(user_data);
  if (!ForwardHybridEvent(
          surface->app,
          nightcap::runtime::WebViewHelperEventType::kRobloxWkHybrid,
          command)) {
    std::cerr << "[webview] could not forward RobloxWKHybrid command\n";
  }
  HandleHybridCommand(manager, surface, command);
  ClearSensitiveString(&command);
}


void UpdateDomainTitle(WebKitWebView* web_view, SurfaceState* surface) {
  if (!surface->app->show_domain_as_title) {
    return;
  }
  const UriPolicyResult policy =
      EvaluateNavigationUri(webkit_web_view_get_uri(web_view));
  if (!policy.allowed || policy.host.empty()) {
    return;
  }
  auto* window_object = static_cast<GObject*>(g_weak_ref_get(&surface->window));
  if (window_object != nullptr) {
    gtk_window_set_title(GTK_WINDOW(window_object), policy.host.c_str());
    g_object_unref(window_object);
  }
}

void SetLoadErrorVisible(WebKitWebView* web_view, bool visible) {
  auto* banner = GTK_REVEALER(
      g_object_get_data(G_OBJECT(web_view), "nightcap-load-error"));
  if (banner != nullptr) {
    if (visible && !gtk_revealer_get_reveal_child(banner)) {
      std::cerr << "[webview] showing page load error with retry action\n";
    }
    gtk_revealer_set_reveal_child(banner, visible);
  }
}

bool ScheduleResourceRetry(WebKitWebView* web_view, const char* uri,
                            const GError* error) {
  // Retry an interrupted verification resource load once, before Roblox's
  // challenge timeout. Certificate failures and verification responses are
  // left to the page and the user; every retry still validates TLS normally.
  if (uri == nullptr ||
      !(g_error_matches(error, G_TLS_ERROR, G_TLS_ERROR_NOT_TLS) ||
        g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CONNECTION_CLOSED) ||
        g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT))) {
    return false;
  }
  const std::string_view url(uri);
  const std::string_view path = url.substr(0, url.find_first_of("?#"));
  constexpr std::string_view kMetadataPath = "/captcha/v1/metadata";
  const bool captcha_metadata =
      path.size() >= kMetadataPath.size() &&
      path.substr(path.size() - kMetadataPath.size()) == kMetadataPath;
  if (!(path.size() >= 3 && path.substr(path.size() - 3) == ".js") &&
      !(path.size() >= 4 && path.substr(path.size() - 4) == ".css") &&
      !captcha_metadata) {
    return false;
  }
  auto* surface = static_cast<SurfaceState*>(
      g_object_get_data(G_OBJECT(web_view), "nightcap-surface-state"));
  if (surface == nullptr || surface->app->terminating) return false;
  if (surface->retry_source != 0) return true;
  if (surface->resource_retries != 0) return false;
  ++surface->resource_retries;
  std::cerr << "[webview] interrupted page resource; retrying page once\n";
  surface->retry_source = g_timeout_add(
      500,
      [](gpointer data) -> gboolean {
        auto* view = WEBKIT_WEB_VIEW(data);
        auto* retried = static_cast<SurfaceState*>(
            g_object_get_data(G_OBJECT(view), "nightcap-surface-state"));
        retried->retry_source = 0;
        if (!retried->app->terminating) {
          webkit_web_view_reload_bypass_cache(view);
        }
        return G_SOURCE_REMOVE;
      },
      web_view);
  return surface->retry_source != 0;
}

void OnResourceFailed(WebKitWebResource* resource, GError* error,
                       gpointer user_data) {
  const auto policy = EvaluateNavigationUri(webkit_web_resource_get_uri(resource));
  std::cerr << "[webview] resource failed host=" << policy.host
            << " domain=" << BoundedLogToken(
                   error ? g_quark_to_string(error->domain) : nullptr, "unknown")
            << " code=" << (error ? error->code : 0) << '\n';
  if (!g_error_matches(error, WEBKIT_NETWORK_ERROR,
                        WEBKIT_NETWORK_ERROR_CANCELLED) &&
      IsEssentialWebResource(webkit_web_resource_get_uri(resource))) {
    auto* web_view = WEBKIT_WEB_VIEW(user_data);
    if (!ScheduleResourceRetry(web_view, webkit_web_resource_get_uri(resource),
                                error)) {
      SetLoadErrorVisible(web_view, true);
    }
  }
}

bool TracingNetwork() {
  static const bool tracing = [] {
    const char* value = std::getenv("NIGHTCAP_WEBVIEW_TRACE");
    return value != nullptr && *value != '\0' && std::string_view(value) != "0";
  }();
  return tracing;
}

bool TracesBody(std::string_view host, std::string_view path) {
  return host.find("px-cloud") != std::string_view::npos || host.find("perimeterx") != std::string_view::npos ||
         host.find("px-cdn") != std::string_view::npos || path.find("challenge") != std::string_view::npos ||
         path.find("captcha") != std::string_view::npos;
}

void FinishTracedBody(GObject* source, GAsyncResult* result, gpointer user_data) {
  std::unique_ptr<std::string> label(static_cast<std::string*>(user_data));
  gsize size = 0;
  guchar* data = webkit_web_resource_get_data_finish(WEBKIT_WEB_RESOURCE(source), result, &size, nullptr);
  if (data == nullptr) return;
  constexpr gsize kShown = 1500;
  std::string body(reinterpret_cast<const char*>(data), std::min(size, kShown));
  for (char& byte : body) {
    if (byte == '\n' || byte == '\r') byte = ' ';
  }
  std::cerr << "[webview-trace] body " << *label << " bytes=" << size << " " << body << '\n';
  g_free(data);
}

void TraceResponse(WebKitWebResource* resource, WebKitURIResponse* response) {
  const char* uri = webkit_web_resource_get_uri(resource);
  const std::string host = EvaluateNavigationUri(uri).host;
  const std::string path = UriPathForLog(uri);
  std::cerr << "[webview-trace] response status=" << (response ? webkit_uri_response_get_status_code(response) : 0)
            << " host=" << host << " path=" << path;
  if (response != nullptr) {
    SoupMessageHeaders* headers = webkit_uri_response_get_http_headers(response);
    if (headers != nullptr) {
      SoupMessageHeadersIter iter;
      soup_message_headers_iter_init(&iter, headers);
      const char* name = nullptr;
      const char* value = nullptr;
      while (soup_message_headers_iter_next(&iter, &name, &value)) {
        if (g_ascii_strcasecmp(name, "set-cookie") == 0) {
          const std::string_view cookie(value);
          std::cerr << " set-cookie=" << cookie.substr(0, cookie.find('='));
        }
      }
    }
  }
  std::cerr << '\n';
  if (TracesBody(host, path)) {
    webkit_web_resource_get_data(resource, nullptr, FinishTracedBody, new std::string(host + path));
  }
}

void OnResourceFinished(WebKitWebResource* resource, gpointer user_data) {
  auto* response = webkit_web_resource_get_response(resource);
  if (TracingNetwork()) TraceResponse(resource, response);
  if (!response || webkit_uri_response_get_status_code(response) < 400) return;
  const auto policy = EvaluateNavigationUri(webkit_web_resource_get_uri(resource));
  std::cerr << "[webview] resource HTTP error host=" << policy.host
            << " path=" << UriPathForLog(webkit_web_resource_get_uri(resource))
            << " status=" << webkit_uri_response_get_status_code(response) << '\n';
  if (HttpErrorHidesPage(webkit_web_resource_get_uri(resource))) {
    SetLoadErrorVisible(WEBKIT_WEB_VIEW(user_data), true);
  }
}

void OnResourceStarted(WebKitWebView* web_view, WebKitWebResource* resource,
                       WebKitURIRequest* request, gpointer) {
  if (TracingNetwork() && request != nullptr) {
    const char* uri = webkit_uri_request_get_uri(request);
    const char* method = webkit_uri_request_get_http_method(request);
    std::cerr << "[webview-trace] request " << (method != nullptr ? method : "GET")
              << " host=" << EvaluateNavigationUri(uri).host << " path=" << UriPathForLog(uri) << '\n';
  }
  g_signal_connect_object(resource, "failed", G_CALLBACK(OnResourceFailed),
                           G_OBJECT(web_view), G_CONNECT_DEFAULT);
  g_signal_connect_object(resource, "finished", G_CALLBACK(OnResourceFinished),
                           G_OBJECT(web_view), G_CONNECT_DEFAULT);
}

// The host's WKWebView reports these to the client's navigation delegate.
void ReportNavigation(WebKitWebView* web_view, SurfaceState* surface,
                      nightcap::runtime::WebViewNavigationState::Stage stage,
                      const char* uri) {
  if (surface == nullptr || !surface->primary || surface->app->terminating) {
    return;
  }
  nightcap::runtime::WebViewNavigationState navigation;
  navigation.stage = stage;
  navigation.can_go_back = webkit_web_view_can_go_back(web_view);
  navigation.can_go_forward = webkit_web_view_can_go_forward(web_view);
  if (uri != nullptr && EvaluateNavigationUri(uri).allowed) {
    navigation.url = uri;
  }
  std::string payload;
  if (!nightcap::runtime::EncodeWebViewNavigationState(navigation, &payload) ||
      !QueueHelperEvent(
          surface->app,
          nightcap::runtime::WebViewHelperEventType::kNavigationState,
          payload)) {
    std::cerr << "[webview] could not report navigation state\n";
  }
  ClearSensitiveString(&payload);
  ClearSensitiveString(&navigation.url);
}

void OnLoadChanged(WebKitWebView* web_view, WebKitLoadEvent event,
                   gpointer user_data) {
  const char* uri = webkit_web_view_get_uri(web_view);
  const UriPolicyResult policy = EvaluateNavigationUri(uri);
  std::cerr << "[webview] load stage=" << LoadEventName(event)
            << " scheme=" << policy.scheme << " host=" << policy.host
            << " path=" << UriPathForLog(uri) << '\n';
  if (event == WEBKIT_LOAD_STARTED) {
    auto* surface = static_cast<SurfaceState*>(user_data);
    if (surface->retry_source != 0) {
      g_source_remove(surface->retry_source);
      surface->retry_source = 0;
    }
    SetLoadErrorVisible(web_view, false);
    surface->load_failed = false;
  }
  if (event == WEBKIT_LOAD_COMMITTED || event == WEBKIT_LOAD_FINISHED) {
    UpdateDomainTitle(web_view, static_cast<SurfaceState*>(user_data));
    auto* surface = static_cast<SurfaceState*>(user_data);
    if (surface != nullptr && surface->app != nullptr) {
      RequestRobloxCookie(surface->app);
    }
    // A failed load also finishes; it was reported as a failure.
    using Stage = nightcap::runtime::WebViewNavigationState::Stage;
    if (event == WEBKIT_LOAD_COMMITTED ||
        (surface != nullptr && !surface->load_failed)) {
      ReportNavigation(web_view, surface,
                       event == WEBKIT_LOAD_COMMITTED ? Stage::kCommitted
                                                      : Stage::kFinished,
                       uri);
    }
  }
}

gboolean OnLoadFailed(WebKitWebView* web_view, WebKitLoadEvent event,
                      const gchar* failing_uri, GError* error,
                      gpointer user_data) {
  const UriPolicyResult policy = EvaluateNavigationUri(failing_uri);
  std::cerr << "[webview] load failed stage=" << LoadEventName(event)
            << " scheme=" << policy.scheme << " host=" << policy.host
            << " domain="
            << BoundedLogToken(error == nullptr
                                   ? nullptr
                                   : g_quark_to_string(error->domain),
                               "unknown")
            << " code=" << (error == nullptr ? 0 : error->code) << '\n';
  auto* surface = static_cast<SurfaceState*>(user_data);
  surface->load_failed = true;
  if (surface->challenge_download) return FALSE;
  if (!g_error_matches(error, WEBKIT_NETWORK_ERROR,
                        WEBKIT_NETWORK_ERROR_CANCELLED)) {
    SetLoadErrorVisible(web_view, true);
    using Stage = nightcap::runtime::WebViewNavigationState::Stage;
    ReportNavigation(web_view, surface,
                     event == WEBKIT_LOAD_COMMITTED ? Stage::kFailed
                                                    : Stage::kFailedProvisional,
                     failing_uri);
  }
  return FALSE;
}

gboolean OnTlsFailure(WebKitWebView* web_view, const gchar* failing_uri,
                      GTlsCertificate* certificate, GTlsCertificateFlags errors,
                      gpointer user_data) {
  const UriPolicyResult policy = EvaluateNavigationUri(failing_uri);
  std::cerr << "[webview] TLS failure scheme=" << policy.scheme
            << " host=" << policy.host
            << " flags=" << static_cast<unsigned int>(errors) << '\n';
  return FALSE;
}

void OnWebProcessTerminated(WebKitWebView* web_view,
                            WebKitWebProcessTerminationReason reason,
                            gpointer user_data) {
  std::cerr << "[webview] web process terminated reason="
            << ProcessTerminationName(reason) << '\n';
}

bool IsChallengePage(const char* uri) {
  if (uri == nullptr) return false;
  GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, nullptr);
  if (parsed == nullptr) return false;
  const bool challenge = g_strcmp0(g_uri_get_scheme(parsed), "https") == 0 &&
                         g_strcmp0(g_uri_get_host(parsed), "www.roblox.com") == 0 &&
                         g_str_has_prefix(g_uri_get_path(parsed), "/challenge/");
  g_uri_unref(parsed);
  return challenge;
}

bool ShowChallengeWithoutCsp(WebKitWebView* web_view, WebKitPolicyDecision* decision, SurfaceState* surface) {
  auto* response = WEBKIT_RESPONSE_POLICY_DECISION(decision);
  if (!webkit_response_policy_decision_is_main_frame_main_resource(response)) return false;
  if (surface->skip_next_response) {
    surface->skip_next_response = false;
    return false;
  }
  WebKitURIRequest* request = webkit_response_policy_decision_get_request(response);
  if (request == nullptr || !IsChallengePage(webkit_uri_request_get_uri(request))) return false;
  surface->challenge_download = true;
  webkit_policy_decision_download(decision);
  return true;
}

std::string ChallengeDownloadPath() {
  gchar* path = g_build_filename(g_get_user_cache_dir(), "nightcap", "webview", "challenge-page.html", nullptr);
  std::string result = path;
  g_free(path);
  return result;
}

void FinishChallengeDownload(WebKitDownload* download, gpointer) {
  WebKitWebView* web_view = webkit_download_get_web_view(download);
  WebKitURIRequest* request = webkit_download_get_request(download);
  auto* surface = web_view == nullptr ? nullptr
                                      : static_cast<SurfaceState*>(
                                            g_object_get_data(G_OBJECT(web_view), "nightcap-surface-state"));
  const std::string path = ChallengeDownloadPath();
  gchar* html = nullptr;
  const bool read = g_file_get_contents(path.c_str(), &html, nullptr, nullptr);
  g_unlink(path.c_str());
  if (surface == nullptr || request == nullptr) {
    g_free(html);
    return;
  }
  surface->challenge_download = false;
  surface->skip_next_response = true;
  if (read) {
    std::cerr << "[webview] challenge page shown without its CSP header\n";
    webkit_web_view_load_html(web_view, html, webkit_uri_request_get_uri(request));
  } else {
    std::cerr << "[webview] challenge page download failed; loading it normally\n";
    webkit_web_view_load_uri(web_view, webkit_uri_request_get_uri(request));
  }
  g_free(html);
}

gboolean DecideChallengeDestination(WebKitDownload* download, gchar*, gpointer) {
  webkit_download_set_allow_overwrite(download, TRUE);
  webkit_download_set_destination(download, ChallengeDownloadPath().c_str());
  return TRUE;
}

void OnDownloadStarted(WebKitNetworkSession*, WebKitDownload* download, gpointer) {
  WebKitWebView* web_view = webkit_download_get_web_view(download);
  auto* surface = web_view == nullptr ? nullptr
                                      : static_cast<SurfaceState*>(
                                            g_object_get_data(G_OBJECT(web_view), "nightcap-surface-state"));
  if (surface == nullptr || !surface->challenge_download) return;
  g_signal_connect(download, "decide-destination", G_CALLBACK(DecideChallengeDestination), nullptr);
  g_signal_connect(download, "finished", G_CALLBACK(FinishChallengeDownload), nullptr);
}

void SettleNavigation(AppState* state, std::uint32_t id, bool allow,
                      const char* reason) {
  const auto held = state->held_navigations.find(id);
  if (held == state->held_navigations.end()) {
    const auto expired = std::find(state->expired_navigations.begin(),
                                   state->expired_navigations.end(), id);
    if (expired != state->expired_navigations.end()) {
      state->expired_navigations.erase(expired);
      std::cerr << "[webview] the client's " << (allow ? "allow" : "cancel")
                << " for navigation id=" << id
                << " came after the helper had let it go on\n";
    } else {
      std::cerr << "[webview] navigation answer for unknown id=" << id
                << " ignored\n";
    }
    return;
  }
  HeldNavigation navigation = std::move(held->second);
  state->held_navigations.erase(held);
  if (navigation.timeout != 0) {
    g_source_remove(navigation.timeout);
  }
  if (allow) {
    webkit_policy_decision_use(navigation.decision);
  } else {
    webkit_policy_decision_ignore(navigation.decision);
  }
  g_object_unref(navigation.decision);
  if (reason != nullptr || !allow) {
    std::cerr << "[webview] navigation id=" << id << " host=" << navigation.host
              << (allow ? " allowed" : " cancelled")
              << (reason != nullptr ? reason : " by the client") << '\n';
  }
}

void SettleAllNavigations(AppState* state) {
  std::vector<std::uint32_t> ids;
  ids.reserve(state->held_navigations.size());
  for (const auto& [id, navigation] : state->held_navigations) {
    ids.push_back(id);
  }
  for (const std::uint32_t id : ids) {
    SettleNavigation(state, id, false, " as the helper closed");
  }
}

struct NavigationTimeout {
  AppState* state = nullptr;
  std::uint32_t id = 0;
};

gboolean OnNavigationAnswerTimeout(gpointer user_data) {
  const auto* timeout = static_cast<const NavigationTimeout*>(user_data);
  const auto held = timeout->state->held_navigations.find(timeout->id);
  if (held != timeout->state->held_navigations.end()) {
    held->second.timeout = 0;
    SettleNavigation(timeout->state, timeout->id, true,
                     " by the helper: the client did not answer in time");
    if (timeout->state->expired_navigations.size() >= kMaximumHeldNavigations) {
      timeout->state->expired_navigations.pop_front();
    }
    timeout->state->expired_navigations.push_back(timeout->id);
  }
  return G_SOURCE_REMOVE;
}

unsigned char NavigationModifiers(unsigned gdk_modifiers) {
  using Request = nightcap::runtime::WebViewNavigationRequest;
  unsigned char flags = 0;
  if ((gdk_modifiers & GDK_SHIFT_MASK) != 0) flags |= Request::kShift;
  if ((gdk_modifiers & GDK_CONTROL_MASK) != 0) flags |= Request::kControl;
  if ((gdk_modifiers & GDK_ALT_MASK) != 0) flags |= Request::kAlt;
  if ((gdk_modifiers & (GDK_SUPER_MASK | GDK_META_MASK)) != 0) flags |= Request::kSuper;
  return flags;
}

bool HoldForHost(AppState* state, WebKitPolicyDecision* decision,
                 WebKitNavigationAction* action, const char* uri,
                 bool new_window, const std::string& host, bool roblox_host) {
  if (!state->host_decides_navigation || !roblox_host || state->terminating ||
      !nightcap::webview::ShouldAskHostAboutNavigation(
          webkit_navigation_action_get_navigation_type(action),
          webkit_navigation_action_is_user_gesture(action) != FALSE,
          webkit_navigation_action_is_redirect(action) != FALSE)) {
    return false;
  }
  if (state->held_navigations.size() >= kMaximumHeldNavigations) {
    std::cerr << "[webview] " << kMaximumHeldNavigations
              << " navigations already wait for the client; host=" << host
              << " allowed by the helper\n";
    return false;
  }
  nightcap::runtime::WebViewNavigationRequest request;
  do {
    request.id = ++state->last_navigation_id;
  } while (request.id == 0 || state->held_navigations.contains(request.id));
  request.type = nightcap::webview::NavigationRequestType(
      webkit_navigation_action_get_navigation_type(action));
  request.new_window = new_window;
  const unsigned button = webkit_navigation_action_get_mouse_button(action);
  request.button = static_cast<unsigned char>(button <= 9 ? button : 0);
  request.modifiers = NavigationModifiers(webkit_navigation_action_get_modifiers(action));
  request.url = uri;
  std::string payload;
  if (!nightcap::runtime::EncodeWebViewNavigationRequest(request, &payload) ||
      !QueueHelperEvent(
          state, nightcap::runtime::WebViewHelperEventType::kNavigationRequest,
          payload)) {
    std::cerr << "[webview] could not ask the client about host=" << host
              << "; allowed by the helper\n";
    return false;
  }
  HeldNavigation held;
  held.decision = WEBKIT_POLICY_DECISION(g_object_ref(decision));
  held.host = host;
  held.timeout = g_timeout_add_seconds_full(
      G_PRIORITY_DEFAULT, kNavigationAnswerSeconds, OnNavigationAnswerTimeout,
      new NavigationTimeout{state, request.id}, [](gpointer data) {
        delete static_cast<NavigationTimeout*>(data);
      });
  state->held_navigations.emplace(request.id, std::move(held));
  return true;
}

gboolean OnDecidePolicy(WebKitWebView* web_view, WebKitPolicyDecision* decision,
                        WebKitPolicyDecisionType type, gpointer user_data) {
  if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
    return ShowChallengeWithoutCsp(web_view, decision, static_cast<SurfaceState*>(user_data));
  }
  if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION &&
      type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
    return FALSE;
  }
  auto* navigation_decision = WEBKIT_NAVIGATION_POLICY_DECISION(decision);
  WebKitNavigationAction* action =
      webkit_navigation_policy_decision_get_navigation_action(
          navigation_decision);
  WebKitURIRequest* request =
      action == nullptr ? nullptr
                        : webkit_navigation_action_get_request(action);
  const char* uri =
      request == nullptr ? nullptr : webkit_uri_request_get_uri(request);
  const UriPolicyResult policy = EvaluateNavigationUri(uri);
  if (!policy.allowed) {
    std::cerr << "[webview] navigation blocked scheme=" << policy.scheme
              << " host=" << policy.host << '\n';
    webkit_policy_decision_ignore(decision);
    return TRUE;
  }
  if (HoldForHost(static_cast<SurfaceState*>(user_data)->app, decision, action,
                  uri, type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION,
                  policy.host,
                  nightcap::webview::HostDecidesNavigationTo(policy))) {
    return TRUE;
  }
  webkit_policy_decision_use(decision);
  return TRUE;
}

void ConfigureWebView(WebKitWebView* web_view, const AppState* app) {
  WebKitSettings* settings = webkit_web_view_get_settings(web_view);
  if (app->disable_hardware_acceleration) {
    webkit_settings_set_hardware_acceleration_policy(
        settings, WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER);
  }
  webkit_settings_set_enable_javascript(settings, TRUE);
  webkit_settings_set_enable_page_cache(settings, TRUE);
  webkit_settings_set_javascript_can_open_windows_automatically(settings, TRUE);
  webkit_settings_set_enable_back_forward_navigation_gestures(
      settings, !app->back_navigation_disabled);
  // The site recognizes the app by this suffix.
  webkit_settings_set_user_agent_with_application_details(settings, "Roblox",
                                                          "Darwin");
  if (TracingNetwork()) {
    webkit_settings_set_enable_write_console_messages_to_stdout(settings, TRUE);
    webkit_settings_set_enable_developer_extras(settings, TRUE);
  }
}

void FinishControlledJavaScript(GObject* source_object, GAsyncResult* result,
                                gpointer user_data) {
  GError* error = nullptr;
  JSCValue* value = webkit_web_view_evaluate_javascript_finish(
      WEBKIT_WEB_VIEW(source_object), result, &error);
  if (error != nullptr) {
    std::cerr << "[webview] controlled JavaScript failed domain="
              << BoundedLogToken(g_quark_to_string(error->domain), "unknown")
              << " code=" << error->code << '\n';
    g_error_free(error);
  } else {
    std::cerr << "[webview] controlled JavaScript completed\n";
  }
  if (value != nullptr) {
    g_object_unref(value);
  }
}

bool ApplyControlCommand(
    AppState* state, nightcap::runtime::WebViewHelperControlCommand* command) {
  using nightcap::runtime::WebViewHelperControlOperation;
  auto* web_view_object =
      static_cast<GObject*>(g_weak_ref_get(&state->primary_web_view));
  auto* window_object =
      static_cast<GObject*>(g_weak_ref_get(&state->primary_window));
  WebKitWebView* web_view =
      web_view_object == nullptr ? nullptr : WEBKIT_WEB_VIEW(web_view_object);
  GtkWindow* window =
      window_object == nullptr ? nullptr : GTK_WINDOW(window_object);
  bool keep_running = true;

  switch (command->operation) {
    case WebViewHelperControlOperation::kLoadUrl:
      if (web_view != nullptr &&
          g_utf8_validate(command->payload.data(),
                          static_cast<gssize>(command->payload.size()),
                          nullptr)) {
        ClearSensitiveString(&state->pending_navigation_url);
        state->pending_navigation_url = command->payload;
        StartInitialLoad(state);
      } else {
        std::cerr << "[webview] rejected URL control without a valid surface\n";
      }
      break;
    case WebViewHelperControlOperation::kSetTitle:
      if (window != nullptr &&
          g_utf8_validate(command->payload.data(),
                          static_cast<gssize>(command->payload.size()),
                          nullptr)) {
        gtk_window_set_title(window, command->payload.c_str());
      } else {
        std::cerr
            << "[webview] rejected title control without a valid surface\n";
      }
      break;
    case WebViewHelperControlOperation::kSetVisible:
      if (window == nullptr) {
        std::cerr
            << "[webview] rejected visibility control without a surface\n";
      } else if (command->visible) {
        gtk_window_present(window);
      } else {
        gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
      }
      break;
    case WebViewHelperControlOperation::kEvaluateJavaScript:
      if (web_view != nullptr &&
          g_utf8_validate(command->payload.data(),
                          static_cast<gssize>(command->payload.size()),
                          nullptr)) {
        webkit_web_view_evaluate_javascript(
            web_view, command->payload.data(),
            static_cast<gssize>(command->payload.size()), nullptr, nullptr,
            nullptr, FinishControlledJavaScript, nullptr);
      } else {
        std::cerr << "[webview] rejected JavaScript control without a valid "
                     "surface\n";
      }
      break;
    case WebViewHelperControlOperation::kSetBackNavigationDisabled:
      state->back_navigation_disabled = command->visible;
      if (web_view != nullptr) {
        webkit_settings_set_enable_back_forward_navigation_gestures(
            webkit_web_view_get_settings(web_view), !command->visible);
      }
      break;
    case WebViewHelperControlOperation::kSetShowDomainAsTitle:
      state->show_domain_as_title = command->visible;
      if (web_view != nullptr) {
        auto* surface = static_cast<SurfaceState*>(
            g_object_get_data(web_view_object, "nightcap-surface-state"));
        if (surface != nullptr) {
          UpdateDomainTitle(web_view, surface);
        }
      }
      break;
    case WebViewHelperControlOperation::kSetRobloxCookie:
    case WebViewHelperControlOperation::kClearRobloxCookie:
    case WebViewHelperControlOperation::kRetainPersistentRobloxCookie:
      ++state->cookie_generation;
      if (state->cookie_generation == 0) {
        BeginTermination(state, "cookie generation exhausted");
        keep_running = false;
        break;
      }
      ClearSensitiveString(&state->pending_roblox_cookie);
      if (command->operation ==
          WebViewHelperControlOperation::kSetRobloxCookie) {
        state->pending_roblox_cookie = command->payload;
        state->pending_cookie_operation = PendingRobloxCookieOperation::kSet;
      } else if (command->operation ==
                 WebViewHelperControlOperation::kClearRobloxCookie) {
        state->pending_cookie_operation = PendingRobloxCookieOperation::kClear;
      } else {
        state->pending_cookie_operation =
            PendingRobloxCookieOperation::kRetainPersistent;
      }
      state->cookie_sync_received = true;
      ApplyPendingRobloxCookie(state);
      break;
    case WebViewHelperControlOperation::kGoBack:
      if (web_view != nullptr && webkit_web_view_can_go_back(web_view)) {
        webkit_web_view_go_back(web_view);
      }
      break;
    case WebViewHelperControlOperation::kGoForward:
      if (web_view != nullptr && webkit_web_view_can_go_forward(web_view)) {
        webkit_web_view_go_forward(web_view);
      }
      break;
    case WebViewHelperControlOperation::kSetCookie:
    case WebViewHelperControlOperation::kDeleteCookie: {
      nightcap::runtime::WebViewCookie cookie;
      if (!nightcap::runtime::DecodeWebViewCookie(command->payload, &cookie) ||
          state->pending_cookies.size() >= kMaximumPendingCookies) {
        std::cerr << "[webview] rejected page cookie control\n";
        break;
      }
      state->pending_cookies.emplace_back(
          command->operation == WebViewHelperControlOperation::kSetCookie,
          std::move(cookie));
      ApplyPendingCookies(state);
      break;
    }
    case WebViewHelperControlOperation::kSetNavigationPolicy:
      state->host_decides_navigation = command->visible;
      std::cerr << "[webview] the client "
                << (command->visible ? "decides" : "does not decide")
                << " Roblox navigations\n";
      break;
    case WebViewHelperControlOperation::kDecideNavigation: {
      std::uint32_t id = 0;
      bool allow = false;
      if (nightcap::runtime::DecodeWebViewNavigationDecision(command->payload,
                                                             &id, &allow)) {
        SettleNavigation(state, id, allow, nullptr);
      }
      break;
    }
    case WebViewHelperControlOperation::kClose:
      BeginTermination(state, "control close received");
      keep_running = false;
      break;
  }

  if (window_object != nullptr) {
    g_object_unref(window_object);
  }
  if (web_view_object != nullptr) {
    g_object_unref(web_view_object);
  }
  return keep_running;
}

gboolean OnControlChannel(gint descriptor, GIOCondition condition,
                          gpointer user_data) {
  auto* state = static_cast<AppState*>(user_data);
  std::array<char, nightcap::runtime::kMaximumWebViewControlPacketBytes>
      packet{};
  while (true) {
    const ssize_t count = recv(descriptor, packet.data(), packet.size(),
                               MSG_DONTWAIT | MSG_TRUNC);
    if (count < 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        break;
      }
      std::cerr << "[webview] control channel read failed: "
                << std::strerror(errno) << '\n';
      state->control_source = 0;
      BeginTermination(state, "control channel failed");
      return G_SOURCE_REMOVE;
    }
    if (count == 0) {
      state->control_source = 0;
      BeginTermination(state, "control channel closed");
      return G_SOURCE_REMOVE;
    }
    if (count > static_cast<ssize_t>(packet.size())) {
      std::cerr << "[webview] rejected oversized control packet\n";
      continue;
    }

    nightcap::runtime::WebViewHelperControlCommand command;
    std::string error;
    if (!nightcap::runtime::DecodeWebViewHelperControlPacket(
            std::string_view(packet.data(), static_cast<std::size_t>(count)),
            &command, &error)) {
      std::cerr << "[webview] rejected malformed control packet: " << error
                << '\n';
      continue;
    }
    const bool keep_running = ApplyControlCommand(state, &command);
    ClearSensitiveString(&command.payload);
    if (!keep_running) {
      state->control_source = 0;
      return G_SOURCE_REMOVE;
    }
  }

  if ((condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) != 0) {
    state->control_source = 0;
    BeginTermination(state, "control channel disconnected");
    return G_SOURCE_REMOVE;
  }
  return G_SOURCE_CONTINUE;
}

void DestroySurfaceState(gpointer data) {
  delete static_cast<SurfaceState*>(data);
}

WebKitWebView* CreateSurface(AppState* app, WebKitWebView* related_view);

GtkWidget* OnCreatePopup(WebKitWebView* parent,
                         WebKitNavigationAction* navigation_action,
                         gpointer user_data) {
  auto* surface = static_cast<SurfaceState*>(user_data);
  WebKitWebView* popup = CreateSurface(surface->app, parent);
  return popup == nullptr ? nullptr : GTK_WIDGET(popup);
}

void OnReadyToShow(WebKitWebView* web_view, gpointer user_data) {
  auto* surface = static_cast<SurfaceState*>(user_data);
  auto* window_object = static_cast<GObject*>(g_weak_ref_get(&surface->window));
  if (window_object != nullptr) {
    gtk_window_present(GTK_WINDOW(window_object));
    g_object_unref(window_object);
  }
}

void OnWindowMapped(GtkWidget*, gpointer) {
  std::cerr << "[webview] window mapped\n";
}

void OnWindowUnmapped(GtkWidget*, gpointer) {
  std::cerr << "[webview] window unmapped\n";
}

void OnWebViewClose(WebKitWebView* web_view, gpointer user_data) {
  auto* surface = static_cast<SurfaceState*>(user_data);
  if (surface->primary) {
    BeginTermination(surface->app, "primary WebView requested close");
    return;
  }
  auto* window_object = static_cast<GObject*>(g_weak_ref_get(&surface->window));
  if (window_object != nullptr) {
    gtk_window_close(GTK_WINDOW(window_object));
    g_object_unref(window_object);
  }
}

gboolean OnWindowCloseRequest(GtkWindow* window, gpointer user_data) {
  auto* surface = static_cast<SurfaceState*>(user_data);
  if (surface->primary && !surface->app->terminating) {
    BeginTermination(surface->app, "primary WebView window closed");
  }
  return FALSE;
}

void ReloadWebPage(WebKitWebView* web_view) {
  if (webkit_web_view_get_uri(web_view) != nullptr) {
    auto* surface = static_cast<SurfaceState*>(
        g_object_get_data(G_OBJECT(web_view), "nightcap-surface-state"));
    if (surface != nullptr) {
      if (surface->retry_source != 0) {
        g_source_remove(surface->retry_source);
        surface->retry_source = 0;
      }
      surface->resource_retries = 0;
    }
    std::cerr << "[webview] page reload requested\n";
    webkit_web_view_reload_bypass_cache(web_view);
  }
}

void OnReloadClicked(GtkButton*, gpointer user_data) {
  ReloadWebPage(WEBKIT_WEB_VIEW(user_data));
}

gboolean OnReloadKeyPressed(GtkEventControllerKey*, guint keyval, guint,
                            GdkModifierType state, gpointer user_data) {
  if (keyval == GDK_KEY_F5 ||
      ((state & GDK_CONTROL_MASK) != 0 &&
       (keyval == GDK_KEY_r || keyval == GDK_KEY_R))) {
    ReloadWebPage(WEBKIT_WEB_VIEW(user_data));
    return TRUE;
  }
  return FALSE;
}

gboolean OnProxyAuthenticate(WebKitWebView*, WebKitAuthenticationRequest* request,
                             gpointer user_data) {
  auto* app = static_cast<AppState*>(user_data);
  if (!webkit_authentication_request_is_for_proxy(request) ||
      !app->proxy.has_value() || app->proxy->username.empty()) {
    return FALSE;
  }
  if (webkit_authentication_request_is_retry(request)) {
    webkit_authentication_request_cancel(request);
    return TRUE;
  }
  WebKitCredential* credential = webkit_credential_new(
      app->proxy->username.c_str(), app->proxy->password.c_str(),
      WEBKIT_CREDENTIAL_PERSISTENCE_NONE);
  webkit_authentication_request_authenticate(request, credential);
  webkit_credential_free(credential);
  return TRUE;
}

WebKitWebView* CreateSurface(AppState* app, WebKitWebView* related_view) {
  WebKitUserContentManager* content_manager = webkit_user_content_manager_new();
  WebKitWebView* web_view = nullptr;
  if (related_view == nullptr) {
    web_view = WEBKIT_WEB_VIEW(g_object_new(
        WEBKIT_TYPE_WEB_VIEW, "network-session", app->network_session,
        "user-content-manager", content_manager, nullptr));
  } else {
    web_view = WEBKIT_WEB_VIEW(
        g_object_new(WEBKIT_TYPE_WEB_VIEW, "related-view", related_view,
                     "user-content-manager", content_manager, nullptr));
  }
  g_object_unref(content_manager);
  if (web_view == nullptr ||
      webkit_web_view_get_network_session(web_view) != app->network_session) {
    std::cerr << "[webview] failed to create a shared-session WebView\n";
    if (web_view != nullptr) {
      g_object_unref(web_view);
    }
    return nullptr;
  }

  g_signal_connect(web_view, "authenticate", G_CALLBACK(OnProxyAuthenticate), app);
  GtkWidget* window = gtk_application_window_new(app->application);
  gtk_window_set_title(GTK_WINDOW(window), "Roblox");
  GtkWidget* header = gtk_header_bar_new();
  GtkWidget* reload = gtk_button_new_from_icon_name("view-refresh-symbolic");
  gtk_widget_set_tooltip_text(reload, "Reload page (Ctrl+R or F5)");
  gtk_accessible_update_property(GTK_ACCESSIBLE(reload),
                                  GTK_ACCESSIBLE_PROPERTY_LABEL,
                                  "Reload page", -1);
  gtk_header_bar_pack_start(GTK_HEADER_BAR(header), reload);
  gtk_window_set_titlebar(GTK_WINDOW(window), header);
  g_signal_connect_object(reload, "clicked", G_CALLBACK(OnReloadClicked),
                           G_OBJECT(web_view), G_CONNECT_DEFAULT);
  GtkEventController* keys = gtk_event_controller_key_new();
  gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
  g_signal_connect_object(keys, "key-pressed", G_CALLBACK(OnReloadKeyPressed),
                           G_OBJECT(web_view), G_CONNECT_DEFAULT);
  gtk_widget_add_controller(window, keys);
  gtk_window_set_default_size(GTK_WINDOW(window),
                              related_view == nullptr ? 1100 : 900,
                              related_view == nullptr ? 760 : 720);
  if (related_view != nullptr) {
    auto* parent_surface = static_cast<SurfaceState*>(
        g_object_get_data(G_OBJECT(related_view), "nightcap-surface-state"));
    if (parent_surface != nullptr) {
      auto* parent_window =
          static_cast<GObject*>(g_weak_ref_get(&parent_surface->window));
      if (parent_window != nullptr) {
        gtk_window_set_transient_for(GTK_WINDOW(window),
                                     GTK_WINDOW(parent_window));
        g_object_unref(parent_window);
      }
    }
  }
  GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget* error_banner = gtk_revealer_new();
  GtkWidget* error_content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
  gtk_widget_set_margin_start(error_content, 12);
  gtk_widget_set_margin_end(error_content, 12);
  gtk_widget_set_margin_top(error_content, 8);
  gtk_widget_set_margin_bottom(error_content, 8);
  GtkWidget* error_message = gtk_label_new(
      "Couldn't load the page. Check your connection and try again.");
  gtk_label_set_wrap(GTK_LABEL(error_message), TRUE);
  gtk_label_set_xalign(GTK_LABEL(error_message), 0);
  gtk_widget_set_hexpand(error_message, TRUE);
  GtkWidget* retry = gtk_button_new_with_label("Retry");
  g_signal_connect_object(retry, "clicked", G_CALLBACK(OnReloadClicked),
                           G_OBJECT(web_view), G_CONNECT_DEFAULT);
  gtk_box_append(GTK_BOX(error_content), error_message);
  gtk_box_append(GTK_BOX(error_content), retry);
  gtk_revealer_set_child(GTK_REVEALER(error_banner), error_content);
  gtk_box_append(GTK_BOX(content), error_banner);
  gtk_widget_set_vexpand(GTK_WIDGET(web_view), TRUE);
  gtk_box_append(GTK_BOX(content), GTK_WIDGET(web_view));
  gtk_window_set_child(GTK_WINDOW(window), content);
  g_object_set_data_full(G_OBJECT(web_view), "nightcap-load-error",
                         g_object_ref(error_banner), g_object_unref);

  auto* surface =
      new SurfaceState(app, GTK_WINDOW(window), related_view == nullptr);
  g_object_set_data_full(G_OBJECT(web_view), "nightcap-surface-state", surface,
                         DestroySurfaceState);
  WebKitUserContentManager* manager =
      webkit_web_view_get_user_content_manager(web_view);
  g_object_set_data(G_OBJECT(manager), "nightcap-web-view", web_view);
  g_signal_connect(manager, "script-message-received::RobloxWKHybrid",
                   G_CALLBACK(OnRobloxWkHybridMessage), surface);
  if (!webkit_user_content_manager_register_script_message_handler(
          manager, nightcap::webview::kRobloxWkHybridHandler, nullptr)) {
    std::cerr << "[webview] failed to register the RobloxWKHybrid handler\n";
    gtk_window_destroy(GTK_WINDOW(window));
    return nullptr;
  }

  ConfigureWebView(web_view, app);
  g_signal_connect(web_view, "resource-load-started",
                   G_CALLBACK(OnResourceStarted), nullptr);
  g_signal_connect(web_view, "load-changed", G_CALLBACK(OnLoadChanged),
                   surface);
  g_signal_connect(web_view, "load-failed", G_CALLBACK(OnLoadFailed), surface);
  g_signal_connect(web_view, "load-failed-with-tls-errors",
                   G_CALLBACK(OnTlsFailure), surface);
  g_signal_connect(web_view, "web-process-terminated",
                   G_CALLBACK(OnWebProcessTerminated), surface);
  g_signal_connect(web_view, "decide-policy", G_CALLBACK(OnDecidePolicy),
                   surface);
  g_signal_connect(web_view, "create", G_CALLBACK(OnCreatePopup), surface);
  g_signal_connect(web_view, "ready-to-show", G_CALLBACK(OnReadyToShow),
                   surface);
  g_signal_connect(web_view, "close", G_CALLBACK(OnWebViewClose), surface);
  g_signal_connect(window, "close-request", G_CALLBACK(OnWindowCloseRequest),
                   surface);
  g_signal_connect(window, "map", G_CALLBACK(OnWindowMapped), nullptr);
  g_signal_connect(window, "unmap", G_CALLBACK(OnWindowUnmapped), nullptr);
  return web_view;
}

void Activate(GtkApplication* application, gpointer user_data) {
  auto* state = static_cast<AppState*>(user_data);
  state->application = application;
  bool wayland_display = false;
#ifdef GDK_WINDOWING_WAYLAND
  wayland_display = GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default());
#endif
  // Software compositing for these small helper windows, including popups,
  // without changing the game's renderer.
  state->disable_hardware_acceleration =
      nightcap::webview::ShouldDisableWebViewHardwareAcceleration(
          std::getenv("WEBKIT_DISABLE_COMPOSITING_MODE"));
  // GTK picks its renderer when a window is realized, which is after this.
  if (nightcap::webview::ShouldForceSoftwareGtkRenderer(
          state->disable_hardware_acceleration, std::getenv("GSK_RENDERER"))) {
    setenv("GSK_RENDERER", "cairo", 0);
  }
  std::cerr << "[webview] display=" << (wayland_display ? "wayland" : "other")
            << " compositing="
            << (state->disable_hardware_acceleration ? "software" : "default")
            << " gdk_disable="
            << nightcap::webview::BoundedLogToken(std::getenv("GDK_DISABLE"),
                                                  "none")
            << '\n';
  if (!InitializeNetworkSession(state)) {
    state->startup_failed = true;
    g_application_quit(G_APPLICATION(application));
    return;
  }
  WebKitWebView* web_view = CreateSurface(state, nullptr);
  if (web_view == nullptr) {
    state->startup_failed = true;
    g_application_quit(G_APPLICATION(application));
    return;
  }

  g_weak_ref_set(&state->primary_web_view, G_OBJECT(web_view));

  // Page cookies first: the first load waits for them.
  ApplyPendingCookies(state);
  ApplyPendingRobloxCookie(state);
  auto* surface = static_cast<SurfaceState*>(
      g_object_get_data(G_OBJECT(web_view), "nightcap-surface-state"));
  auto* window_object = static_cast<GObject*>(g_weak_ref_get(&surface->window));
  if (window_object != nullptr) {
    g_weak_ref_set(&state->primary_window, window_object);
    gtk_window_present(GTK_WINDOW(window_object));
    g_object_unref(window_object);
  }
  if (!QueueHelperEvent(
          state, nightcap::runtime::WebViewHelperEventType::kReady, {})) {
    state->startup_failed = true;
    BeginTermination(state, "could not publish helper readiness");
  }
}

} // namespace

int main(int argc, char *argv[]) {
  if (argc != 1) {
    std::cerr << "nightcap_webview_helper accepts its request only on stdin\n";
    return EXIT_FAILURE;
  }
  std::string request;
  AppState state;
  std::string error;
  if (!ReadRequest(&request)) {
    ClearSensitiveString(&request);
    std::cerr << "invalid webview request: cannot read bounded stdin request\n";
    return EXIT_FAILURE;
  }
  if (!nightcap::runtime::DecodeWebViewRequest(request, &state.initial_url,
                                               &error)) {
    ClearSensitiveString(&request);
    std::cerr << "invalid webview request: " << error << '\n';
    return EXIT_FAILURE;
  }
  ClearSensitiveString(&request);
  if (!PrepareControlChannel()) {
    ClearSensitiveString(&state.initial_url);
    std::cerr << "invalid webview control channel\n";
    return EXIT_FAILURE;
  }
  // Configure only this helper and its children, before GTK/WebKit starts
  // threads or creates any network session or web process.
  if (!ConfigureSandboxForHost()) {
    ClearSensitiveString(&state.initial_url);
    return EXIT_FAILURE;
  }
  g_weak_ref_init(&state.primary_web_view, nullptr);
  g_weak_ref_init(&state.primary_window, nullptr);

  if (const std::optional<std::string> gdk_disable =
          nightcap::webview::GdkDisableWithoutGl(
              nightcap::webview::ShouldDisableWebViewHardwareAcceleration(
                  std::getenv("WEBKIT_DISABLE_COMPOSITING_MODE")),
              std::getenv("GDK_DISABLE"))) {
    setenv("GDK_DISABLE", gdk_disable->c_str(), 1);
  }

  const char* flatpak_id = std::getenv("FLATPAK_ID");
  GtkApplication *application = gtk_application_new(
      flatpak_id != nullptr ? flatpak_id : "org.nightcap.WebViewHelper",
      G_APPLICATION_NON_UNIQUE);
  state.application = application;
  g_signal_connect(application, "activate", G_CALLBACK(Activate), &state);
  state.termination_source =
      g_unix_signal_add(SIGTERM, OnTerminationSignal, &state);
  state.control_source = g_unix_fd_add(
      nightcap::runtime::kWebViewHelperControlDescriptor,
      static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL),
      OnControlChannel, &state);
  int status = EXIT_FAILURE;
  if (state.control_source == 0) {
    state.startup_failed = true;
  } else {
    status = g_application_run(G_APPLICATION(application), argc, argv);
  }
  SettleAllNavigations(&state);
  if (state.control_source != 0) {
    g_source_remove(state.control_source);
    state.control_source = 0;
  }
  if (state.hybrid_write_source != 0) {
    g_source_remove(state.hybrid_write_source);
    state.hybrid_write_source = 0;
  }
  if (state.termination_source != 0) {
    g_source_remove(state.termination_source);
    state.termination_source = 0;
  }
  g_object_unref(application);
  if (state.network_session != nullptr) {
    g_object_unref(state.network_session);
  }
  g_weak_ref_clear(&state.primary_window);
  g_weak_ref_clear(&state.primary_web_view);
  close(nightcap::runtime::kWebViewHelperControlDescriptor);
  ClearSensitiveString(&state.initial_url);
  ClearSensitiveString(&state.pending_navigation_url);
  ClearSensitiveString(&state.pending_roblox_cookie);
  ClearSensitiveString(&state.last_reported_roblox_cookie);
  for (std::string& packet : state.pending_hybrid_packets) {
    ClearSensitiveString(&packet);
  }
  return state.startup_failed ? EXIT_FAILURE : status;
}
