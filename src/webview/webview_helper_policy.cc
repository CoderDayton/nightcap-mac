// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "webview/webview_helper_policy.h"

#include <glib.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

#include "nightcap/webview/roblox_challenge_features.h"

namespace nightcap {
namespace webview {
namespace {

constexpr std::size_t kMaximumHybridIdentifierBytes = 128;
constexpr std::size_t kMaximumCallbackIdentifierBytes = 1024;

bool ReadBoundedString(const nlohmann::json& object, const char* key,
                       std::size_t maximum_bytes, std::string* value,
                       bool optional = false) {
  const auto found = object.find(key);
  if (found == object.end()) {
    if (optional) {
      value->clear();
      return true;
    }
    return false;
  }
  if (!found->is_string()) {
    return false;
  }
  const auto& text = found->get_ref<const std::string&>();
  if (text.size() > maximum_bytes ||
      std::any_of(text.begin(), text.end(), [](unsigned char character) {
        return character < 0x20 || character == 0x7f;
      })) {
    return false;
  }
  *value = text;
  return true;
}

bool ExtractBoundedJscString(JSCValue* value, std::string* text) {
  if (value == nullptr || text == nullptr || !jsc_value_is_string(value)) {
    return false;
  }
  GBytes* bytes = jsc_value_to_string_as_bytes(value);
  if (bytes == nullptr) {
    return false;
  }
  gsize size = 0;
  const auto* data = static_cast<const char*>(g_bytes_get_data(bytes, &size));
  const bool valid =
      data != nullptr && size != 0 && size <= kMaximumHybridCommandBytes;
  if (valid) {
    text->assign(data, size);
  }
  g_bytes_unref(bytes);
  return valid;
}

bool IsRobloxHost(const char* host) {
  if (host == nullptr) {
    return false;
  }
  constexpr std::string_view kRoot = "roblox.com";
  const std::string_view value(host);
  if (value.size() < kRoot.size()) {
    return false;
  }
  const std::string_view suffix = value.substr(value.size() - kRoot.size());
  if (g_ascii_strcasecmp(std::string(suffix).c_str(),
                         std::string(kRoot).c_str()) != 0) {
    return false;
  }
  return value.size() == kRoot.size() ||
         value[value.size() - kRoot.size() - 1] == '.';
}

}  // namespace

bool ShouldDisableWebKitSandbox(std::string_view kernel_version,
                                const char* sandbox_override) {
  return sandbox_override == nullptr &&
         (kernel_version.find("FreeBSD") != std::string_view::npos ||
          kernel_version.find("freebsd.org") != std::string_view::npos);
}

bool ShouldDisableWebViewHardwareAcceleration(
    const char* compositing_override) {
  return compositing_override == nullptr ||
         std::string_view(compositing_override) != "0";
}

bool ShouldForceSoftwareGtkRenderer(bool software_compositing,
                                    const char* renderer_override) {
  return software_compositing && renderer_override == nullptr;
}


std::optional<std::string> GdkDisableWithoutGl(bool software_compositing,
                                               const char* current) {
  if (!software_compositing) {
    return std::nullopt;
  }
  if (current == nullptr || *current == '\0') {
    return "gl";
  }
  std::string_view remaining(current);
  while (!remaining.empty()) {
    const std::size_t comma = remaining.find(',');
    if (remaining.substr(0, comma) == "gl") {
      return std::nullopt;
    }
    if (comma == std::string_view::npos) {
      break;
    }
    remaining.remove_prefix(comma + 1);
  }
  return std::string(current) + ",gl";
}

std::string UriPathForLog(const char* uri) {
  if (uri == nullptr) return "none";
  GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, nullptr);
  if (parsed == nullptr) return "none";
  const char* path = g_uri_get_path(parsed);
  std::string result =
      BoundedLogToken(path != nullptr && *path != '\0' ? path : "/", "/");
  g_uri_unref(parsed);
  return result;
}

bool IsEssentialWebResource(const char* uri) {
  if (uri == nullptr) return false;
  const UriPolicyResult policy = EvaluateNavigationUri(uri);
  if (!policy.allowed) return false;
  if (policy.host == "css.rbxcdn.com" || policy.host == "js.rbxcdn.com") {
    return true;
  }
  if (policy.host != "arkoselabs.roblox.com" &&
      policy.host != "apis.rbxcdn.com") return false;
  GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, nullptr);
  if (parsed == nullptr) return false;
  const char* path = g_uri_get_path(parsed);
  const bool essential =
      path != nullptr &&
      (policy.host == "apis.rbxcdn.com"
           ? std::string_view(path) == "/captcha/v1/metadata"
           : g_str_has_prefix(path, "/v2/") || g_str_has_prefix(path, "/fc/"));
  g_uri_unref(parsed);
  return essential;
}

bool HttpErrorHidesPage(const char* uri) {
  if (!IsEssentialWebResource(uri)) return false;
  GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, nullptr);
  if (parsed == nullptr) return false;
  const bool puzzle_api = g_strcmp0(g_uri_get_host(parsed), "arkoselabs.roblox.com") == 0 &&
                          g_str_has_prefix(g_uri_get_path(parsed), "/fc/");
  g_uri_unref(parsed);
  return !puzzle_api;
}

std::string BoundedLogToken(const char* value, std::string_view fallback) {
  if (value == nullptr || *value == '\0') {
    return std::string(fallback);
  }
  constexpr std::size_t kMaximumLogTokenBytes = 128;
  std::string token;
  for (const char byte : std::string_view(value)) {
    const auto character = static_cast<unsigned char>(byte);
    if (token.size() == kMaximumLogTokenBytes) {
      break;
    }
    token.push_back(character >= 0x21 && character <= 0x7e
                        ? static_cast<char>(character)
                        : '?');
  }
  return token;
}

bool ShouldAskHostAboutNavigation(WebKitNavigationType type, bool user_gesture, bool redirect) {
  if (redirect) return false;
  switch (type) {
    case WEBKIT_NAVIGATION_TYPE_LINK_CLICKED:
    case WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED: return true;
    case WEBKIT_NAVIGATION_TYPE_OTHER: return user_gesture;
    case WEBKIT_NAVIGATION_TYPE_BACK_FORWARD:
    case WEBKIT_NAVIGATION_TYPE_RELOAD:
    case WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED: return false;
  }
  return false;
}

bool HostDecidesNavigationTo(const UriPolicyResult& policy) {
  return policy.privileged_bridge_allowed && policy.host != "arkoselabs.roblox.com";
}

runtime::WebViewNavigationRequest::Type NavigationRequestType(WebKitNavigationType type) {
  using Type = runtime::WebViewNavigationRequest::Type;
  switch (type) {
    case WEBKIT_NAVIGATION_TYPE_LINK_CLICKED: return Type::kLinkClicked;
    case WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED: return Type::kFormSubmitted;
    case WEBKIT_NAVIGATION_TYPE_BACK_FORWARD: return Type::kBackForward;
    case WEBKIT_NAVIGATION_TYPE_RELOAD: return Type::kReload;
    case WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED: return Type::kFormResubmitted;
    case WEBKIT_NAVIGATION_TYPE_OTHER: return Type::kOther;
  }
  return Type::kOther;
}

UriPolicyResult EvaluateNavigationUri(const char* uri) {
  UriPolicyResult result;
  if (uri == nullptr) {
    return result;
  }
  const std::string_view text(uri);
  if (text == "about:srcdoc" || text == "about:blank" ||
      (text.starts_with("about:blank") &&
       (text[11] == '#' || text[11] == '?'))) {
    result.allowed = true;
    result.scheme = "about";
    result.host = "none";
    return result;
  }

  GError* parse_error = nullptr;
  GUri* parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, &parse_error);
  if (parse_error != nullptr) {
    g_error_free(parse_error);
  }
  if (parsed == nullptr) {
    return result;
  }

  const char* scheme = g_uri_get_scheme(parsed);
  const char* host = g_uri_get_host(parsed);
  result.scheme = BoundedLogToken(scheme, "invalid");
  result.host = BoundedLogToken(host, "none");
  const int port = g_uri_get_port(parsed);
  result.allowed =
      scheme != nullptr && g_ascii_strcasecmp(scheme, "https") == 0 &&
      host != nullptr && *host != '\0' &&
      g_uri_get_userinfo(parsed) == nullptr && (port == -1 || port == 443);
  result.privileged_bridge_allowed = result.allowed && IsRobloxHost(host);
  g_uri_unref(parsed);
  return result;
}

const char* CaptchaEventName(CaptchaEventType type) {
  return type == CaptchaEventType::kSuccess ? "CaptchaSuccess" : "CaptchaShown";
}

bool ExtractRobloxWkHybridCommand(JSCValue* value, std::string* command) {
  if (value == nullptr || command == nullptr || !jsc_value_is_object(value)) {
    return false;
  }
  JSCValue* property = jsc_value_object_get_property(value, "command");
  const bool extracted = ExtractBoundedJscString(property, command);
  if (property != nullptr) {
    g_object_unref(property);
  }
  return extracted;
}

bool ParseCaptchaEvent(std::string_view command, CaptchaEvent* event) {
  if (event == nullptr || command.empty() ||
      command.size() > kMaximumHybridCommandBytes) {
    return false;
  }
  const nlohmann::json message = nlohmann::json::parse(
      command.begin(), command.end(), nullptr, false, false);
  if (message.is_discarded() || !message.is_object()) {
    return false;
  }

  std::string module;
  std::string function;
  if (!ReadBoundedString(message, "moduleID", kMaximumHybridIdentifierBytes,
                         &module) ||
      !ReadBoundedString(message, "functionName", kMaximumHybridIdentifierBytes,
                         &function) ||
      module != "Navigation" || function != "navigateToFeature") {
    return false;
  }
  const auto parameters = message.find("params");
  if (parameters == message.end() || !parameters->is_object()) {
    return false;
  }
  const auto navigation = parameters->find("params");
  if (navigation == parameters->end() || !navigation->is_object()) {
    return false;
  }

  std::string feature;
  if (!ReadBoundedString(*navigation, "feature", kMaximumHybridIdentifierBytes,
                         &feature) ||
      !ReadBoundedString(message, "callbackID", kMaximumCallbackIdentifierBytes,
                         &event->callback_id, true)) {
    return false;
  }
  if (feature == "CaptchaShown") {
    event->type = CaptchaEventType::kShown;
    return true;
  }
  if (IsRobloxChallengeSolvedFeature(feature)) {
    event->type = CaptchaEventType::kSuccess;
    return true;
  }
  return false;
}

std::string BuildCallbackScript(std::string_view callback_id) {
  const std::string quoted_callback = nlohmann::json(callback_id).dump();
  return "(() => { try { if (window.Roblox.Hybrid && "
         "window.Roblox.Hybrid.Bridge.nativeCallback && typeof "
         "window.Roblox.Hybrid.Bridge.nativeCallback === \"function\") { "
         "window.Roblox.Hybrid.Bridge.nativeCallback(" +
         quoted_callback +
         ", true, {}); return true; } } catch (_) {} return false; })();";
}

}  // namespace webview
}  // namespace nightcap
