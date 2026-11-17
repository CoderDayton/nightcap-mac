// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "webview/webview_helper_policy.h"

#include <gtest/gtest.h>
#include <jsc/jsc.h>

#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace nightcap {
namespace webview {
namespace {

class ScopedEnvironment final {
 public:
  ScopedEnvironment(const char* name, const char* value) : name_(name) {
    const char* current = std::getenv(name);
    if (current != nullptr) {
      had_value_ = true;
      old_value_ = current;
    }
    setenv(name, value, 1);
  }

  ~ScopedEnvironment() {
    if (had_value_) {
      setenv(name_.c_str(), old_value_.c_str(), 1);
    } else {
      unsetenv(name_.c_str());
    }
  }

  ScopedEnvironment(const ScopedEnvironment&) = delete;
  ScopedEnvironment& operator=(const ScopedEnvironment&) = delete;

 private:
  std::string name_;
  std::string old_value_;
  bool had_value_ = false;
};

class JavaScriptContext final {
 public:
  JavaScriptContext() : context_(jsc_context_new()) {}
  ~JavaScriptContext() { g_object_unref(context_); }

  JavaScriptContext(const JavaScriptContext&) = delete;
  JavaScriptContext& operator=(const JavaScriptContext&) = delete;

  JSCContext* get() const { return context_; }

 private:
  JSCContext* context_ = nullptr;
};

JSCValue* Evaluate(JSCContext* context, std::string_view script) {
  return jsc_context_evaluate(context, script.data(),
                              static_cast<gssize>(script.size()));
}

bool EvaluateBoolean(JSCContext* context, std::string_view script,
                     bool* result) {
  JSCValue* value = Evaluate(context, script);
  if (value == nullptr || !jsc_value_is_boolean(value)) {
    if (value != nullptr) {
      g_object_unref(value);
    }
    return false;
  }
  *result = jsc_value_to_boolean(value);
  g_object_unref(value);
  return true;
}

bool EvaluateString(JSCContext* context, std::string_view script,
                    std::string* result) {
  JSCValue* value = Evaluate(context, script);
  if (value == nullptr || !jsc_value_is_string(value)) {
    if (value != nullptr) {
      g_object_unref(value);
    }
    return false;
  }
  char* text = jsc_value_to_string(value);
  *result = text == nullptr ? std::string() : std::string(text);
  g_free(text);
  g_object_unref(value);
  return true;
}

void EvaluateForSideEffects(JSCContext* context, std::string_view script) {
  JSCValue* value = Evaluate(context, script);
  ASSERT_NE(value, nullptr);
  g_object_unref(value);
}

TEST(WebViewHelperPolicyTest, DisablesSandboxForFreeBsdLinuxulator) {
  EXPECT_TRUE(ShouldDisableWebKitSandbox(
      "Linux version 5.15.0 (FreeBSD 15.1-RELEASE-p2 GENERIC)", nullptr));
  EXPECT_TRUE(ShouldDisableWebKitSandbox(
      "Linux version 5.15.0 (root@releng1.nyi.freebsd.org)", nullptr));
}

TEST(WebViewHelperPolicyTest, KeepsSandboxForOtherOrUnknownKernels) {
  for (const char* version : {"", "Linux version 7.1.9-arch1-2",
                              "Linux version 6.12.0 (Debian)",
                              "Linux version 5.15.0", "NetBSD 10.1"}) {
    EXPECT_FALSE(ShouldDisableWebKitSandbox(version, nullptr)) << version;
  }
}

TEST(WebViewHelperPolicyTest, HonorsExplicitSandboxEnvironment) {
  for (const char* override_value : {"0", "1", ""}) {
    EXPECT_FALSE(ShouldDisableWebKitSandbox(
        "Linux version 5.15.0 (FreeBSD 15.1-RELEASE)", override_value));
    EXPECT_FALSE(ShouldDisableWebKitSandbox(
        "Linux version 7.1.9-arch1-2", override_value));
  }
}

// The security check page rendered black on Cinnamon (X11) with hardware
// compositing, as it did on Wayland.
TEST(WebViewHelperPolicyTest, UsesSoftwareCompositingByDefault) {
  EXPECT_TRUE(ShouldDisableWebViewHardwareAcceleration(nullptr));
}

TEST(WebViewHelperPolicyTest, HonorsExplicitCompositingEnvironment) {
  EXPECT_FALSE(ShouldDisableWebViewHardwareAcceleration("0"));
  for (const char* value : {"1", "", "false"}) {
    EXPECT_TRUE(ShouldDisableWebViewHardwareAcceleration(value));
  }
}

TEST(WebViewHelperPolicyTest, ForcesCairoRendererWithSoftwareCompositing) {
  EXPECT_TRUE(ShouldForceSoftwareGtkRenderer(true, nullptr));
  EXPECT_FALSE(ShouldForceSoftwareGtkRenderer(false, nullptr));
}

TEST(WebViewHelperPolicyTest, HonorsExplicitGtkRendererEnvironment) {
  for (bool software_compositing : {false, true}) {
    for (const char* value : {"gl", "vulkan", "cairo", ""}) {
      EXPECT_FALSE(ShouldForceSoftwareGtkRenderer(software_compositing, value));
    }
  }
}

TEST(WebViewHelperPolicyTest, DisablesGtkGlWithSoftwareCompositing) {
  EXPECT_EQ(GdkDisableWithoutGl(true, nullptr), "gl");
  EXPECT_EQ(GdkDisableWithoutGl(true, ""), "gl");
  EXPECT_EQ(GdkDisableWithoutGl(true, "vulkan"), "vulkan,gl");
}

TEST(WebViewHelperPolicyTest, KeepsGdkDisableWhenGlIsOffOrHardwareCompositing) {
  EXPECT_EQ(GdkDisableWithoutGl(true, "gl"), std::nullopt);
  EXPECT_EQ(GdkDisableWithoutGl(true, "vulkan,gl"), std::nullopt);
  EXPECT_EQ(GdkDisableWithoutGl(false, nullptr), std::nullopt);
  EXPECT_EQ(GdkDisableWithoutGl(false, "vulkan"), std::nullopt);
}

TEST(WebViewHelperPolicyTest, AllowsOnlyTlsTopLevelNavigation) {
  const UriPolicyResult roblox =
      EvaluateNavigationUri("https://www.roblox.com/login");
  EXPECT_TRUE(roblox.allowed);
  EXPECT_TRUE(roblox.privileged_bridge_allowed);
  const UriPolicyResult captcha =
      EvaluateNavigationUri("HTTPS://client-api.arkoselabs.com:443/");
  EXPECT_TRUE(captcha.allowed);
  EXPECT_FALSE(captcha.privileged_bridge_allowed);
  for (const char* frame : {"about:blank", "about:blank#fragment", "about:blank?x", "about:srcdoc"}) {
    EXPECT_TRUE(EvaluateNavigationUri(frame).allowed) << frame;
    EXPECT_FALSE(EvaluateNavigationUri(frame).privileged_bridge_allowed) << frame;
  }
  EXPECT_TRUE(EvaluateNavigationUri("https://apis.roblox.com/")
                  .privileged_bridge_allowed);
  EXPECT_FALSE(EvaluateNavigationUri("https://evilroblox.com/")
                   .privileged_bridge_allowed);

  for (const char* rejected : {
           "http://www.roblox.com/login",
           "file:///etc/passwd",
           "data:text/html,test",
           "javascript:alert(1)",
           "https://user@www.roblox.com/login",
           "https://www.roblox.com:444/login",
           "about:config",
           "about:blankx",
           "https:///missing-host",
       }) {
    EXPECT_FALSE(EvaluateNavigationUri(rejected).allowed) << rejected;
  }
  EXPECT_FALSE(EvaluateNavigationUri(nullptr).allowed);
}

TEST(WebViewHelperPolicyTest, DiagnosticsNeverRetainPathOrQuery) {
  const UriPolicyResult result = EvaluateNavigationUri(
      "https://www.roblox.com/login?state=SECRET_CALLBACK_TOKEN");
  EXPECT_TRUE(result.allowed);
  EXPECT_EQ(result.scheme, "https");
  EXPECT_EQ(result.host, "www.roblox.com");
  EXPECT_EQ(result.host.find("SECRET_CALLBACK_TOKEN"), std::string::npos);
}

TEST(WebViewHelperPolicyTest, ParsesOnlyTypedCaptchaNavigationEvents) {
  CaptchaEvent event;
  EXPECT_TRUE(ParseCaptchaEvent(
      R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":{"params":{"feature":"CaptchaShown"}},"callbackID":"shown-1"})",
      &event));
  EXPECT_EQ(event.type, CaptchaEventType::kShown);
  EXPECT_EQ(event.callback_id, "shown-1");

  EXPECT_TRUE(ParseCaptchaEvent(
      R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":{"params":{"feature":"CaptchaSuccess"}}})",
      &event));
  EXPECT_EQ(event.type, CaptchaEventType::kSuccess);
  EXPECT_TRUE(event.callback_id.empty());

  EXPECT_TRUE(ParseCaptchaEvent(
      R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":{"params":{"data":{"challengeType":"captcha"},"feature":"challengeCompleted"}},"callbackID":"challenge-complete-1"})",
      &event));
  EXPECT_EQ(event.type, CaptchaEventType::kSuccess);
  EXPECT_EQ(event.callback_id, "challenge-complete-1");

  for (
      std::string_view rejected : {
          R"({"moduleID":"Browser","functionName":"navigateToFeature","params":{"params":{"feature":"CaptchaSuccess"}}})",
          R"({"moduleID":"Navigation","functionName":"openUserProfile","params":{"params":{"feature":"CaptchaSuccess"}}})",
          R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":{"params":{"feature":"Settings"}}})",
          R"({"moduleID":"Navigation","functionName":"navigateToFeature","params":{"feature":"CaptchaSuccess"}})",
          R"({not-json})",
      }) {
    EXPECT_FALSE(ParseCaptchaEvent(rejected, &event)) << rejected;
  }
}

TEST(WebViewHelperPolicyTest, AcceptsTheWkHybridMessageShape) {
  JavaScriptContext context;
  std::string command;
  CaptchaEvent event;
  JSCValue* wk_hybrid = Evaluate(context.get(), R"JS(({
    command: JSON.stringify({
      moduleID: "Navigation",
      functionName: "navigateToFeature",
      params: {params: {feature: "CaptchaSuccess"}},
      callbackID: "wk-callback"
    })
  }))JS");
  ASSERT_NE(wk_hybrid, nullptr);
  EXPECT_TRUE(ExtractRobloxWkHybridCommand(wk_hybrid, &command));
  g_object_unref(wk_hybrid);
  EXPECT_TRUE(ParseCaptchaEvent(command, &event));
  EXPECT_EQ(event.type, CaptchaEventType::kSuccess);
  EXPECT_EQ(event.callback_id, "wk-callback");

  JSCValue* oversized =
      Evaluate(context.get(), "({command: 'a'.repeat(65537)})");
  ASSERT_NE(oversized, nullptr);
  EXPECT_FALSE(ExtractRobloxWkHybridCommand(oversized, &command));
  g_object_unref(oversized);
}


TEST(WebViewHelperPolicyTest, CallbackScriptEscapesIdAndConfirmsDelivery) {
  JavaScriptContext context;
  EvaluateForSideEffects(context.get(), R"JS(
    var compromised = false;
    var callbackArgs = null;
    var window = {Roblox: {Hybrid: {Bridge: {
      nativeCallback: (id, success, payload) => {
        callbackArgs = [id, success, payload];
      }
    }}}};
  )JS");
  const std::string callback_id =
      "callback-'); globalThis.compromised = true; //";
  const std::string callback_script = BuildCallbackScript(callback_id);

  bool confirmed = false;
  EXPECT_TRUE(EvaluateBoolean(context.get(), callback_script, &confirmed));
  EXPECT_TRUE(confirmed);
  std::string received_id;
  EXPECT_TRUE(EvaluateString(context.get(), "callbackArgs[0]", &received_id));
  EXPECT_EQ(received_id, callback_id);
  bool arguments_are_exact = false;
  EXPECT_TRUE(EvaluateBoolean(
      context.get(),
      "callbackArgs[1] === true && Object.keys(callbackArgs[2]).length === 0 "
      "&& compromised === false",
      &arguments_are_exact));
  EXPECT_TRUE(arguments_are_exact);
}

TEST(WebViewHelperPolicyTest, CallbackRequiresNativeCallbackFunction) {
  JavaScriptContext context;
  EvaluateForSideEffects(context.get(),
                         "var window = {Roblox: {Hybrid: {Bridge: {}}}};");
  bool confirmed = true;
  EXPECT_TRUE(
      EvaluateBoolean(context.get(), BuildCallbackScript("id"), &confirmed));
  EXPECT_FALSE(confirmed);
}


TEST(WebViewHelperPolicyTest, LogPathDropsQueryAndFragment) {
  EXPECT_EQ(UriPathForLog("https://www.roblox.com/challenge/cdn/hybrid"
                          "?generic-challenge-id=secret#frag"),
            "/challenge/cdn/hybrid");
  EXPECT_EQ(UriPathForLog("https://www.roblox.com"), "/");
  EXPECT_EQ(UriPathForLog(nullptr), "none");
  EXPECT_EQ(UriPathForLog("not a uri"), "none");
}


TEST(WebViewHelperPolicyTest, LeavesChallengeApiErrorsToThePuzzle) {
  EXPECT_TRUE(HttpErrorHidesPage("https://arkoselabs.roblox.com/v2/public-key/api.js"));
  EXPECT_TRUE(HttpErrorHidesPage("https://js.rbxcdn.com/app.js"));
  EXPECT_FALSE(HttpErrorHidesPage("https://arkoselabs.roblox.com/fc/audio/?session_token=x"));
  EXPECT_FALSE(HttpErrorHidesPage("https://arkoselabs.roblox.com/fc/gt2/public_key/test"));
  EXPECT_FALSE(HttpErrorHidesPage("https://metrics.roblox.com/v1/batch"));
  EXPECT_FALSE(HttpErrorHidesPage(nullptr));
}

TEST(WebViewHelperPolicyTest, ShowsLoadErrorsForContentWithoutTelemetryNoise) {
  for (const char* uri : {
           "https://arkoselabs.roblox.com/v2/public-key/api.js",
           "https://arkoselabs.roblox.com/fc/gt2/public_key/test",
           "https://css.rbxcdn.com/styles.css", "https://js.rbxcdn.com/app.js",
           "https://apis.rbxcdn.com/captcha/v1/metadata",
       }) {
    EXPECT_TRUE(IsEssentialWebResource(uri)) << uri;
  }
  for (const char* uri : {
           "https://arkoselabs.roblox.com/metrics/ui",
           "https://metrics.roblox.com/v1/batch",
           "https://ecsv2.roblox.com/www/e.png",
           "https://apis.roblox.com/some-guest-endpoint",
           "https://apis.rbxcdn.com/some-guest-endpoint",
           "https://arkoselabs.roblox.com.evil.example/v2/api.js",
           "http://arkoselabs.roblox.com/v2/api.js", "about:blank", "",
       }) {
    EXPECT_FALSE(IsEssentialWebResource(uri)) << uri;
  }
  EXPECT_FALSE(IsEssentialWebResource(nullptr));
}

TEST(WebViewHelperPolicyTest, AsksTheHostOnlyAboutNavigationsThePersonStarted) {
  EXPECT_TRUE(ShouldAskHostAboutNavigation(WEBKIT_NAVIGATION_TYPE_LINK_CLICKED, false, false));
  EXPECT_TRUE(ShouldAskHostAboutNavigation(WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED, false, false));
  EXPECT_TRUE(ShouldAskHostAboutNavigation(WEBKIT_NAVIGATION_TYPE_OTHER, true, false));
  EXPECT_FALSE(ShouldAskHostAboutNavigation(WEBKIT_NAVIGATION_TYPE_OTHER, false, false))
      << "the host's own loads and frames loading themselves";
  EXPECT_FALSE(ShouldAskHostAboutNavigation(WEBKIT_NAVIGATION_TYPE_LINK_CLICKED, true, true))
      << "a redirect of a navigation already answered";
  EXPECT_FALSE(ShouldAskHostAboutNavigation(WEBKIT_NAVIGATION_TYPE_BACK_FORWARD, true, false));
  EXPECT_FALSE(ShouldAskHostAboutNavigation(WEBKIT_NAVIGATION_TYPE_RELOAD, true, false));
  EXPECT_FALSE(ShouldAskHostAboutNavigation(WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED, true, false));

  EXPECT_TRUE(HostDecidesNavigationTo(EvaluateNavigationUri("https://www.roblox.com/games/1")));
  EXPECT_TRUE(HostDecidesNavigationTo(EvaluateNavigationUri("https://roblox.com/upgrades/robux")));
  EXPECT_FALSE(HostDecidesNavigationTo(EvaluateNavigationUri("https://arkoselabs.roblox.com/fc/gc/")))
      << "the captcha decides its own frames";
  EXPECT_FALSE(HostDecidesNavigationTo(EvaluateNavigationUri("https://www.roblox.com.example.org/")));
  EXPECT_FALSE(HostDecidesNavigationTo(EvaluateNavigationUri("http://www.roblox.com/")));

  using Type = runtime::WebViewNavigationRequest::Type;
  EXPECT_EQ(NavigationRequestType(WEBKIT_NAVIGATION_TYPE_LINK_CLICKED), Type::kLinkClicked);
  EXPECT_EQ(NavigationRequestType(WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED), Type::kFormSubmitted);
  EXPECT_EQ(NavigationRequestType(WEBKIT_NAVIGATION_TYPE_BACK_FORWARD), Type::kBackForward);
  EXPECT_EQ(NavigationRequestType(WEBKIT_NAVIGATION_TYPE_RELOAD), Type::kReload);
  EXPECT_EQ(NavigationRequestType(WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED), Type::kFormResubmitted);
  EXPECT_EQ(NavigationRequestType(WEBKIT_NAVIGATION_TYPE_OTHER), Type::kOther);
}

}  // namespace
}  // namespace webview
}  // namespace nightcap
