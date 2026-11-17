// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "webkit.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "appkit/ak.h"
#include "foundation/fnd.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "registry.h"

#if NIGHTCAP_HAVE_WEBVIEW
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/webview_helper_launcher.h"
#endif

namespace nightcap::darwin {

void* block_copy(const void* raw);
void block_release(const void* raw);
void ensure_foundation_defined();

namespace {

using namespace fnd;

constexpr const char* kAuthCookieName = ".ROBLOSECURITY";
constexpr const char* kWebKitInstallName = "/System/Library/Frameworks/WebKit.framework/Versions/A/WebKit";

#if NIGHTCAP_HAVE_WEBVIEW
class HelperPage final : public webkit::Page {
 public:
  explicit HelperPage(std::shared_ptr<runtime::WebViewHelperProcess> process) : process_(std::move(process)) {}
  ~HelperPage() override { close(); }
  bool running() override { return process_->running(); }
  bool load(const std::string& url) override { return process_->LoadUrl(url); }
  bool evaluate(const std::string& script) override { return process_->EvaluateJavaScript(script); }
  bool set_auth_cookie(const std::string& value) override { return process_->SetRobloxCookie(value); }
  bool clear_auth_cookie() override { return process_->ClearRobloxCookie(); }
  bool set_cookie(const webkit::Cookie& cookie) override { return process_->SetCookie(convert(cookie)); }
  bool delete_cookie(const webkit::Cookie& cookie) override { return process_->DeleteCookie(convert(cookie)); }
  bool go_back() override { return process_->GoBack(); }
  bool go_forward() override { return process_->GoForward(); }
  bool decide(std::uint32_t id, bool allow) override { return process_->DecideNavigation(id, allow); }
  bool set_navigation_policy(bool host_decides) override { return process_->SetNavigationPolicy(host_decides); }
  std::vector<webkit::Event> drain() override {
    std::vector<runtime::WebViewHelperEvent> raw;
    process_->DrainEvents(&raw);
    std::vector<webkit::Event> events;
    for (runtime::WebViewHelperEvent& event : raw) {
      switch (event.type) {
        case runtime::WebViewHelperEventType::kReady: events.push_back({webkit::Event::kReady, {}}); break;
        case runtime::WebViewHelperEventType::kRobloxWkHybrid:
          events.push_back({webkit::Event::kScriptMessage, std::move(event.payload)});
          break;
        case runtime::WebViewHelperEventType::kRobloxCookie:
          events.push_back({webkit::Event::kAuthCookie, std::move(event.payload)});
          break;
        case runtime::WebViewHelperEventType::kNavigationState: {
          runtime::WebViewNavigationState state;
          if (!runtime::DecodeWebViewNavigationState(event.payload, &state)) break;
          webkit::Navigation navigation;
          navigation.stage = static_cast<webkit::Navigation::Stage>(state.stage);
          navigation.can_go_back = state.can_go_back;
          navigation.can_go_forward = state.can_go_forward;
          events.push_back({webkit::Event::kNavigation, std::move(state.url), navigation});
          break;
        }
        case runtime::WebViewHelperEventType::kNavigationRequest: {
          runtime::WebViewNavigationRequest request;
          if (!runtime::DecodeWebViewNavigationRequest(event.payload, &request)) {
            std::fputs("[nightcap] web view: a malformed navigation request was dropped; the browser decides it\n", stderr);
            break;
          }
          webkit::Event out{webkit::Event::kNavigationRequest, std::move(request.url)};
          out.request = {static_cast<webkit::NavigationRequest::Type>(request.type), request.id, request.new_window,
                         request.button, request.modifiers};
          events.push_back(std::move(out));
          break;
        }
        case runtime::WebViewHelperEventType::kExecuteRoblox: break;
      }
    }
    return events;
  }
  void close() override { process_->RequestClose(); }

 private:
  static runtime::WebViewCookie convert(const webkit::Cookie& cookie) {
    runtime::WebViewCookie out;
    out.name = cookie.name;
    out.value = cookie.value;
    out.domain = cookie.domain;
    out.path = cookie.path;
    out.secure = cookie.secure;
    return out;
  }

  std::shared_ptr<runtime::WebViewHelperProcess> process_;
};
#endif

std::unique_ptr<webkit::Page> open_helper(const std::string& url, std::string* error) {
#if NIGHTCAP_HAVE_WEBVIEW
  const std::filesystem::path helper =
      runtime::FindHelperProgram(runtime::ProcessEnvironment(), "NIGHTCAP_WEBVIEW_HELPER", "nightcap_webview_helper");
  if (helper.empty()) {
    *error = "nightcap_webview_helper was not found";
    return nullptr;
  }
  runtime::WebViewHelperLaunchResult launched = runtime::LaunchWebViewHelper(helper, url);
  if (!launched) {
    *error = launched.error.empty() ? "the web view helper did not start" : launched.error;
    return nullptr;
  }
  return std::make_unique<HelperPage>(std::move(launched.process));
#else
  (void)url;
  *error = "this build has no web view helper";
  return nullptr;
#endif
}

struct WebView {
  Id configuration = nullptr;
  Id navigation_delegate = nullptr, ui_delegate = nullptr;  // weak
  Id url = nullptr;
  std::unique_ptr<webkit::Page> page;
  std::uint64_t page_generation = 0;
  bool ready = false, finish_owed = false;
  bool can_go_back = false, can_go_forward = false;
};

std::mutex g_lock;
webkit::Opener g_opener = open_helper;
bool g_default_opener = true;
std::unordered_map<Id, WebView*> g_views;
std::string g_auth_cookie;
std::vector<Id> g_cookies;  // every cookie but the sign-in one
std::atomic<bool> g_pump_queued{false}, g_pump_thread{false};
std::uint64_t g_page_generations = 0;
Class g_configuration, g_preferences, g_controller, g_store, g_cookie_store, g_message, g_web_view, g_legacy_preferences,
    g_navigation_action, g_frame_info;

WebView* view_of(Id self) {
  const auto found = g_views.find(self);
  return found != g_views.end() ? found->second : nullptr;
}
WebView* view_made(Id self) {
  WebView*& view = g_views[self];
  if (view == nullptr) view = new WebView;
  return view;
}

// Runs a block on the main queue, as WebKit completes its requests.
struct Completion {
  void* block;
  Id argument;
  int arguments;
};
void complete_later(const void* block, int arguments, Id argument = nullptr) {
  if (block == nullptr) return;
  auto* completion = new Completion{block_copy(block), argument != nullptr ? objc::retain(argument) : nullptr, arguments};
  queue_async_f(main_queue_object(), completion, [](void* raw) {
    auto* c = static_cast<Completion*>(raw);
    if (c->arguments == 0) call_block<void>(c->block);
    else if (c->arguments == 1) call_block<void, Id>(c->block, c->argument);
    else call_block<void, Id, Id>(c->block, c->argument, Id{nullptr});
    if (c->argument != nullptr) objc::release(c->argument);
    block_release(c->block);
    delete c;
  });
}

bool responds(Id object, const char* name) {
  return object != nullptr && msg<signed char>(object, "respondsToSelector:", objc::sel_register(name)) != 0;
}

Id error_of(const std::string& text) {
  Id info = dictionary_from({{constant_string("NSLocalizedDescription"), string_utf8(text)}});
  return msg(as_id(objc::class_named("NSError")), "errorWithDomain:code:userInfo:", constant_string("WebKitErrorDomain"), std::int64_t{1}, info);
}

// ---- Cookies. One store, as the client only uses the default data store.

std::string text_of(Id cookie, const char* key) {
  Id value = cookie != nullptr ? msg(cookie, key) : nullptr;
  return value != nullptr ? utf8_of(value) : std::string();
}

webkit::Cookie cookie_of(Id cookie) {
  return {text_of(cookie, "name"), text_of(cookie, "value"), text_of(cookie, "domain"), text_of(cookie, "path"),
          msg<signed char>(cookie, "isSecure") != 0};
}

// The helper takes only roblox.com cookies; any other stays in this store.
void send_cookie(webkit::Page& page, Id cookie, bool set) {
  const webkit::Cookie value = cookie_of(cookie);
  if (!(set ? page.set_cookie(value) : page.delete_cookie(value))) {
    std::fprintf(stderr, "[nightcap] web view: cookie %s for %s is not passed to the browser window\n", value.name.c_str(),
                 value.domain.c_str());
  }
}

void cookie_set(Id, Sel, Id cookie, const void* done) {
  if (cookie != nullptr) {
    const std::lock_guard guard(g_lock);
    if (text_of(cookie, "name") == kAuthCookieName) {
      g_auth_cookie = text_of(cookie, "value");
      for (auto& [object, view] : g_views) {
        if (view->page != nullptr) view->page->set_auth_cookie(g_auth_cookie);
      }
    } else {
      const auto same = [&](Id other) {
        return text_of(other, "name") == text_of(cookie, "name") && text_of(other, "domain") == text_of(cookie, "domain") &&
               text_of(other, "path") == text_of(cookie, "path");
      };
      for (Id& held : g_cookies) {
        if (!same(held)) continue;
        objc::release(held);
        held = nullptr;
      }
      std::erase(g_cookies, nullptr);
      g_cookies.push_back(objc::retain(cookie));
      for (auto& [object, view] : g_views) {
        if (view->page != nullptr) send_cookie(*view->page, cookie, true);
      }
    }
  }
  complete_later(done, 0);
}

void cookie_delete(Id, Sel, Id cookie, const void* done) {
  if (cookie != nullptr && text_of(cookie, "name") == kAuthCookieName) {
    const std::lock_guard guard(g_lock);
    g_auth_cookie.clear();
    for (auto& [object, view] : g_views) {
      if (view->page != nullptr) view->page->clear_auth_cookie();
    }
  } else if (cookie != nullptr) {
    const std::lock_guard guard(g_lock);
    for (Id& held : g_cookies) {
      if (text_of(held, "name") != text_of(cookie, "name") || text_of(held, "domain") != text_of(cookie, "domain") ||
          text_of(held, "path") != text_of(cookie, "path")) {
        continue;
      }
      objc::release(held);
      held = nullptr;
    }
    std::erase(g_cookies, nullptr);
    for (auto& [object, view] : g_views) {
      if (view->page != nullptr) send_cookie(*view->page, cookie, false);
    }
  }
  complete_later(done, 0);
}

void cookie_all(Id, Sel, const void* handler) {
  std::vector<Id> cookies;
  std::string auth;
  {
    const std::lock_guard guard(g_lock);
    cookies = g_cookies;
    auth = g_auth_cookie;
  }
  if (!auth.empty()) {
    // The NSHTTPCookie property keys by value.
    Id properties = dictionary_from({{constant_string("Name"), constant_string(kAuthCookieName)},
                                     {constant_string("Value"), string_utf8(auth)},
                                     {constant_string("Domain"), constant_string(".roblox.com")},
                                     {constant_string("Path"), constant_string("/")},
                                     {constant_string("Secure"), constant_string("TRUE")}});
    if (Id cookie = msg(as_id(objc::class_named("NSHTTPCookie")), "cookieWithProperties:", properties)) cookies.push_back(cookie);
  }
  complete_later(handler, 1, array_from(cookies));
}

template <Class* cls>
Id shared(Id, Sel) {
  static Id object = make_instance(*cls);
  return object;
}

// ---- WKPreferences takes any key; the client sets developerExtrasEnabled by KVC.

Id preferences_values(Id self) {
  if (state_slot(self) == nullptr) state_slot(self) = msg(cmsg(g_classes.mutable_dictionary, "alloc"), "init");
  return state<objc::Object>(self);
}
void preferences_set(Id self, Sel, Id value, Id key) {
  if (key == nullptr) return;
  if (value != nullptr) msg<void>(preferences_values(self), "setObject:forKey:", value, key);
  else msg<void>(preferences_values(self), "removeObjectForKey:", key);
}
Id preferences_get(Id self, Sel, Id key) { return key != nullptr ? msg(preferences_values(self), "objectForKey:", key) : nullptr; }
void release_state(Id self, Sel) {
  if (Id held = state<objc::Object>(self)) objc::release(held);
  state_slot(self) = nullptr;
  objc::instance_dispose(self);
}

// ---- WKUserContentController keeps its handlers by name, strongly, as WebKit does.

void controller_add(Id self, Sel, Id handler, Id name) {
  if (handler == nullptr || name == nullptr) return;
  msg<void>(preferences_values(self), "setObject:forKey:", handler, name);
}
void controller_remove(Id self, Sel, Id name) {
  if (name != nullptr) msg<void>(preferences_values(self), "removeObjectForKey:", name);
}

struct Message {
  Id name, body;
};
Id message_name(Id self, Sel) { return state<Message>(self)->name; }
Id message_body(Id self, Sel) { return state<Message>(self)->body; }
void message_dealloc(Id self, Sel) {
  if (Message* message = state<Message>(self)) {
    objc::release(message->name);
    objc::release(message->body);
    delete message;
  }
  state_slot(self) = nullptr;
  objc::instance_dispose(self);
}

// ---- WKWebViewConfiguration.

struct Configuration {
  Id preferences = nullptr, controller = nullptr, application_name = nullptr;
};
Id configuration_init(Id self, Sel) {
  auto* configuration = new Configuration;
  configuration->preferences = make_instance(g_preferences);
  configuration->controller = make_instance(g_controller);
  state_slot(self) = configuration;
  return self;
}
void configuration_dealloc(Id self, Sel) {
  if (Configuration* configuration = state<Configuration>(self)) {
    for (Id held : {configuration->preferences, configuration->controller, configuration->application_name}) {
      if (held != nullptr) objc::release(held);
    }
    delete configuration;
  }
  state_slot(self) = nullptr;
  objc::instance_dispose(self);
}
Id configuration_preferences(Id self, Sel) { return state<Configuration>(self)->preferences; }
Id configuration_controller(Id self, Sel) { return state<Configuration>(self)->controller; }
Id configuration_application_name(Id self, Sel) { return state<Configuration>(self)->application_name; }
// The helper's user agent ends in the client's default name, Roblox/Darwin, whatever is set here.
void configuration_set_application_name(Id self, Sel, Id name) {
  Configuration* configuration = state<Configuration>(self);
  Id copy = name != nullptr ? msg(name, "copy") : nullptr;
  if (configuration->application_name != nullptr) objc::release(configuration->application_name);
  configuration->application_name = copy;
}

// ---- WKWebView.

// Sets a property the client may observe, telling its key-value observers.
template <typename T>
void announce(Id self, const char* key, T& field, T value) {
  if (field == value) return;
  Id name = constant_string(key);
  msg<void>(self, "willChangeValueForKey:", name);
  field = value;
  msg<void>(self, "didChangeValueForKey:", name);
}

void set_url(Id self, WebView* view, const std::string& text) {
  Id url = msg(as_id(objc::class_named("NSURL")), "URLWithString:", string_utf8(text));
  if (url == nullptr || (view->url != nullptr && msg<signed char>(view->url, "isEqual:", url) != 0)) return;
  Id name = constant_string("URL");
  msg<void>(self, "willChangeValueForKey:", name);
  if (view->url != nullptr) objc::release(view->url);
  view->url = objc::retain(url);
  msg<void>(self, "didChangeValueForKey:", name);
}

void navigated(Id self, WebView* view, const webkit::Event& event) {
  announce(self, "canGoBack", view->can_go_back, event.navigation.can_go_back);
  announce(self, "canGoForward", view->can_go_forward, event.navigation.can_go_forward);
  if (!event.payload.empty()) set_url(self, view, event.payload);
  if (event.navigation.stage == webkit::Navigation::kFinished) {
    // Sent once the browser window is up: the client takes its spinner down and refreshes its back button there.
    view->finish_owed = true;
    return;
  }
  Id delegate = objc::weak_load_retained(&view->navigation_delegate);
  switch (event.navigation.stage) {
    case webkit::Navigation::kCommitted:
      if (responds(delegate, "webView:didCommitNavigation:")) msg<void>(delegate, "webView:didCommitNavigation:", self, Id{nullptr});
      break;
    case webkit::Navigation::kFailed:
      if (responds(delegate, "webView:didFailNavigation:withError:")) {
        msg<void>(delegate, "webView:didFailNavigation:withError:", self, Id{nullptr}, error_of("the page could not be loaded"));
      }
      break;
    case webkit::Navigation::kFailedProvisional:
      if (responds(delegate, "webView:didFailProvisionalNavigation:withError:")) {
        msg<void>(delegate, "webView:didFailProvisionalNavigation:withError:", self, Id{nullptr},
                  error_of("the page could not be loaded"));
      }
      break;
    case webkit::Navigation::kFinished: break;
  }
  if (delegate != nullptr) objc::release(delegate);
}

struct NavigationAction {
  Id request = nullptr, target_frame = nullptr, source_frame = nullptr;
  std::int64_t type = -1, button = 0;
  std::uint64_t modifier_flags = 0;
};
Id action_request(Id self, Sel) { return state<NavigationAction>(self)->request; }
std::int64_t action_type(Id self, Sel) { return state<NavigationAction>(self)->type; }
Id action_target_frame(Id self, Sel) { return state<NavigationAction>(self)->target_frame; }
Id action_source_frame(Id self, Sel) { return state<NavigationAction>(self)->source_frame; }
std::uint64_t action_modifier_flags(Id self, Sel) { return state<NavigationAction>(self)->modifier_flags; }
std::int64_t action_button(Id self, Sel) { return state<NavigationAction>(self)->button; }
void action_dealloc(Id self, Sel) {
  if (NavigationAction* action = state<NavigationAction>(self)) {
    for (Id held : {action->request, action->target_frame, action->source_frame}) {
      if (held != nullptr) objc::release(held);
    }
    delete action;
  }
  state_slot(self) = nullptr;
  objc::instance_dispose(self);
}

signed char frame_is_main(Id, Sel) { return 1; }
Id frame_request(Id self, Sel) { return state<objc::Object>(self); }

Id make_frame(Id request) {
  Id frame = make_instance(g_frame_info);
  state_slot(frame) = objc::retain(request);
  return frame;
}

std::int64_t navigation_type_of(webkit::NavigationRequest::Type type) {
  switch (type) {
    case webkit::NavigationRequest::kLinkClicked: return 0;
    case webkit::NavigationRequest::kFormSubmitted: return 1;
    case webkit::NavigationRequest::kBackForward: return 2;
    case webkit::NavigationRequest::kReload: return 3;
    case webkit::NavigationRequest::kFormResubmitted: return 4;
    case webkit::NavigationRequest::kOther: break;
  }
  return -1;
}

std::uint64_t mac_modifier_flags(unsigned char modifiers) {
  std::uint64_t flags = 0;
  if ((modifiers & webkit::NavigationRequest::kShift) != 0) flags |= 1 << 17;
  if ((modifiers & webkit::NavigationRequest::kControl) != 0) flags |= 1 << 18;
  if ((modifiers & webkit::NavigationRequest::kAlt) != 0) flags |= 1 << 19;
  if ((modifiers & webkit::NavigationRequest::kSuper) != 0) flags |= 1 << 20;
  return flags;
}

std::int64_t mac_button_number(unsigned char gdk_button) {
  switch (gdk_button) {
    case 0:
    case 1: return 0;
    case 2: return 2;
    case 3: return 1;
    default: return gdk_button - 1;
  }
}

Id make_action(const webkit::Event& event, Id source_url) {
  Id url = msg(as_id(objc::class_named("NSURL")), "URLWithString:", string_utf8(event.payload));
  Id request = url != nullptr ? msg(as_id(objc::class_named("NSURLRequest")), "requestWithURL:", url) : nullptr;
  if (request == nullptr) return nullptr;
  auto* action = new NavigationAction;
  action->request = objc::retain(request);
  action->type = navigation_type_of(event.request.type);
  action->button = mac_button_number(event.request.button);
  action->modifier_flags = mac_modifier_flags(event.request.modifiers);
  Id source = source_url != nullptr ? msg(as_id(objc::class_named("NSURLRequest")), "requestWithURL:", source_url) : nullptr;
  action->source_frame = make_frame(source != nullptr ? source : request);
  if (!event.request.new_window) action->target_frame = make_frame(request);
  Id object = make_instance(g_navigation_action);
  state_slot(object) = action;
  return object;
}

struct PolicyTarget {
  Id web;
  std::uint64_t generation;
  std::uint32_t id;
};

struct PolicyAnswer {
  PolicyTarget target;
  std::atomic<bool> answered{false};
};

struct PolicyDecision {
  PolicyTarget target;
  bool allow;
};

void send_decision(const PolicyTarget& target, bool allow) {
  queue_async_f(main_queue_object(), new PolicyDecision{target, allow}, [](void* raw) {
    const std::unique_ptr<PolicyDecision> decision(static_cast<PolicyDecision*>(raw));
    const PolicyTarget& to = decision->target;
    WebView* view = view_of(to.web);
    if (view == nullptr || view->page == nullptr || view->page_generation != to.generation) {
      std::fprintf(stderr, "[nightcap] web view: navigation %u was answered after its page closed\n", to.id);
      return;
    }
    if (!view->page->decide(to.id, decision->allow)) {
      std::fprintf(stderr, "[nightcap] web view: navigation %u could not be answered; the browser decides it\n", to.id);
    }
  });
}

void policy_answered(void* block, std::int64_t policy) {
  auto* answer = static_cast<PolicyAnswer*>(host_block_context(block));
  if (answer == nullptr) return;
  const std::uint32_t id = answer->target.id;
  if (answer->answered.exchange(true)) {
    std::fprintf(stderr, "[nightcap] web view: navigation %u was answered twice; the second answer is ignored\n", id);
    return;
  }
  bool allow = true;
  switch (policy) {
    case 0: allow = false; break;
    case 1:
    case 3: break;
    case 2:
      allow = false;
      std::fprintf(stderr, "[nightcap] web view: navigation %u asked to download, which the browser does not offer\n", id);
      break;
    default:
      std::fprintf(stderr, "[nightcap] web view: navigation %u has unknown policy %lld; allowed\n", id,
                   static_cast<long long>(policy));
      break;
  }
  send_decision(answer->target, allow);
}

void policy_dropped(void* context) {
  const std::unique_ptr<PolicyAnswer> answer(static_cast<PolicyAnswer*>(context));
  if (answer->answered.load()) return;
  std::fprintf(stderr, "[nightcap] web view: the client released navigation %u unanswered; allowed\n", answer->target.id);
  send_decision(answer->target, true);
}

constexpr const char* kDecide = "webView:decidePolicyForNavigationAction:decisionHandler:";

void tell_navigation_policy(WebView* view) {
  if (view->page == nullptr) return;
  Id delegate = objc::weak_load_retained(&view->navigation_delegate);
  const bool decides = responds(delegate, kDecide);
  if (delegate != nullptr) objc::release(delegate);
  if (!view->page->set_navigation_policy(decides)) {
    std::fputs("[nightcap] web view: the browser was not told whether the client decides navigations\n", stderr);
  }
}

void ask_policy(Id self, WebView* view, const webkit::Event& event) {
  const std::uint32_t id = event.request.id;
  Id delegate = objc::weak_load_retained(&view->navigation_delegate);
  Id action = responds(delegate, kDecide) ? make_action(event, view->url) : nullptr;
  void* handler = nullptr;
  if (action != nullptr) {
    auto* answer = new PolicyAnswer{{self, view->page_generation, id}};
    handler = make_host_block(reinterpret_cast<void*>(&policy_answered), answer, policy_dropped);
    if (handler == nullptr) delete answer;
  }
  if (handler != nullptr) {
    msg<void>(delegate, kDecide, self, action, static_cast<const void*>(handler));
    block_release(handler);
  } else {
    if (delegate != nullptr && action == nullptr && responds(delegate, kDecide)) {
      std::fprintf(stderr, "[nightcap] web view: navigation %u has an unreadable URL; the browser decides it\n", id);
    }
    if (!view->page->decide(id, true)) {
      std::fprintf(stderr, "[nightcap] web view: navigation %u could not be answered; the browser decides it\n", id);
    }
  }
  if (action != nullptr) objc::release(action);
  if (delegate != nullptr) objc::release(delegate);
}

void deliver(Id self, WebView* view, const webkit::Event& event) {
  switch (event.kind) {
    case webkit::Event::kNavigationRequest: ask_policy(self, view, event); break;
    case webkit::Event::kReady: view->ready = true; break;
    case webkit::Event::kNavigation: navigated(self, view, event); break;
    case webkit::Event::kAuthCookie: {
      const std::lock_guard guard(g_lock);
      g_auth_cookie = event.payload;
      break;
    }
    case webkit::Event::kScriptMessage: {
      Id controller = view->configuration != nullptr ? state<Configuration>(view->configuration)->controller : nullptr;
      Id name = constant_string("RobloxWKHybrid");
      Id handler = controller != nullptr ? msg(preferences_values(controller), "objectForKey:", name) : nullptr;
      if (handler == nullptr) break;
      Id message = make_instance(g_message);
      Id body = dictionary_from({{constant_string("command"), string_utf8(event.payload)}});
      state_slot(message) = new Message{objc::retain(name), objc::retain(body)};
      msg<void>(handler, "userContentController:didReceiveScriptMessage:", controller, message);
      objc::release(message);
      break;
    }
  }
}

void pump_view(Id self) {
  WebView* view = view_of(self);
  if (view == nullptr || view->page == nullptr) return;
  objc::retain(self);
  for (const webkit::Event& event : view->page->drain()) {
    deliver(self, view, event);
    if ((view = view_of(self)) == nullptr || view->page == nullptr) break;
  }
  view = view_of(self);
  if (view != nullptr && view->page != nullptr) {
    Id delegate = objc::weak_load_retained(&view->navigation_delegate);
    if (!view->page->running()) {
      // The user closed the browser window: press the panel's close button, which is the client's own way out.
      view->page.reset();
      view->ready = view->finish_owed = false;
      announce(self, "canGoBack", view->can_go_back, false);
      announce(self, "canGoForward", view->can_go_forward, false);
      if (responds(delegate, "closeButtonAction:")) msg<void>(delegate, "closeButtonAction:", self);
      else if (responds(delegate, "webViewWebContentProcessDidTerminate:")) msg<void>(delegate, "webViewWebContentProcessDidTerminate:", self);
    } else if (view->ready && view->finish_owed) {
      // The client takes its spinner down here.
      view->finish_owed = false;
      if (responds(delegate, "webView:didFinishNavigation:")) msg<void>(delegate, "webView:didFinishNavigation:", self, Id{nullptr});
    }
    if (delegate != nullptr) objc::release(delegate);
  }
  objc::release(self);
}

void pump_all(void*) {
  g_pump_queued.store(false);
  std::vector<Id> views;
  for (const auto& [object, view] : g_views) {
    if (view->page != nullptr) views.push_back(object);
  }
  for (Id object : views) pump_view(object);
}

void start_pump_thread() {
  if (!g_default_opener || g_pump_thread.exchange(true)) return;
  std::thread([] {
    for (;;) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      if (!g_pump_queued.exchange(true)) queue_async_f(main_queue_object(), nullptr, pump_all);
    }
  }).detach();
}

Id web_init_configured(Id self, Sel, ak::Rect frame, Id configuration) {
  self = msg<Id, ak::Rect>(self, "initWithFrame:", frame);
  if (self != nullptr && is_kind(configuration, g_configuration)) view_made(self)->configuration = objc::retain(configuration);
  return self;
}
Id web_configuration(Id self, Sel) {
  WebView* view = view_made(self);
  if (view->configuration == nullptr) view->configuration = msg(cmsg(g_configuration, "alloc"), "init");
  return view->configuration;
}
void web_set_navigation_delegate(Id self, Sel, Id delegate) {
  WebView* view = view_made(self);
  objc::weak_store(&view->navigation_delegate, delegate);
  tell_navigation_policy(view);
}
void web_set_ui_delegate(Id self, Sel, Id delegate) { objc::weak_store(&view_made(self)->ui_delegate, delegate); }
Id web_navigation_delegate(Id self, Sel) { return keep(objc::weak_load_retained(&view_made(self)->navigation_delegate)); }
Id web_ui_delegate(Id self, Sel) { return keep(objc::weak_load_retained(&view_made(self)->ui_delegate)); }
Id web_url(Id self, Sel) {
  const WebView* view = view_of(self);
  return view != nullptr ? view->url : nullptr;
}

std::atomic<BrowserHandler> g_browser{nullptr};

std::string host_of(const std::string& url) {
  const std::size_t start = url.find("://");
  if (start == std::string::npos) return {};
  const std::size_t end = url.find_first_of("/?#:@", start + 3);
  return url.substr(start + 3, end == std::string::npos ? std::string::npos : end - start - 3);
}

void hand_off(Id self, const std::string& url) {
  if (url.starts_with("https://") || url.starts_with("http://")) {
    const BrowserHandler browser = g_browser.load();
    const bool opened = browser != nullptr && browser(url);
    std::fprintf(stderr, "[nightcap] web view: %s %s in the desktop browser\n", opened ? "opened" : "could not open",
                 host_of(url).c_str());
  }
  queue_async_f(main_queue_object(), objc::retain(self), [](void* raw) {
    Id web = static_cast<Id>(raw);
    WebView* view = view_of(web);
    if (view != nullptr && view->page == nullptr) {
      Id delegate = objc::weak_load_retained(&view->navigation_delegate);
      if (responds(delegate, "closeButtonAction:")) msg<void>(delegate, "closeButtonAction:", web);
      if (delegate != nullptr) objc::release(delegate);
    }
    objc::release(web);
  });
}

void fail_load(Id self, WebView* view, const std::string& why) {
  std::fprintf(stderr, "[nightcap] web view: %s\n", why.c_str());
  Id delegate = objc::weak_load_retained(&view->navigation_delegate);
  if (responds(delegate, "webView:didFailProvisionalNavigation:withError:")) {
    msg<void>(delegate, "webView:didFailProvisionalNavigation:withError:", self, Id{nullptr}, error_of(why));
  }
  if (delegate != nullptr) objc::release(delegate);
}

Id web_load(Id self, Sel, Id request) {
  WebView* view = view_made(self);
  Id url = request != nullptr ? msg(request, "URL") : nullptr;
  Id absolute = url != nullptr ? msg(url, "absoluteString") : nullptr;
  if (absolute == nullptr) return nullptr;
  const std::string text = utf8_of(absolute);
  objc::retain(url);
  if (view->url != nullptr) objc::release(view->url);
  view->url = url;
  if (view->page != nullptr && view->page->running()) {
    if (!view->page->load(text)) fail_load(self, view, "the browser window refused " + text);
    return nullptr;
  }
  std::string error;
  webkit::Opener opener;
  std::string auth;
  std::vector<Id> cookies;
  {
    const std::lock_guard guard(g_lock);
    opener = g_opener;
    auth = g_auth_cookie;
    for (Id cookie : g_cookies) cookies.push_back(objc::retain(cookie));
  }
  view->page = opener ? opener(text, &error) : nullptr;
  view->page_generation = ++g_page_generations;
  view->ready = view->finish_owed = false;
  if (view->page != nullptr) {
    // The helper holds its first load until it has these cookies and is told which sign-in to use.
    tell_navigation_policy(view);
    for (Id cookie : cookies) send_cookie(*view->page, cookie, true);
    view->page->set_auth_cookie(auth);
    start_pump_thread();
  }
  for (Id cookie : cookies) objc::release(cookie);
  if (view->page == nullptr) {
    fail_load(self, view, error.empty() ? "no browser window could be opened" : error);
    hand_off(self, text);
  }
  return nullptr;
}

void web_moved_to_window(Id self, Sel) {
  const WebView* moved = view_of(self);
  if (moved == nullptr || moved->page == nullptr || msg(self, "window") != nullptr) return;
  queue_async_f(main_queue_object(), objc::retain(self), [](void* raw) {
    Id web = static_cast<Id>(raw);
    WebView* view = view_of(web);
    if (view != nullptr && view->page != nullptr && msg(web, "window") == nullptr) {
      view->page->close();
      view->page.reset();
      view->ready = view->finish_owed = false;
    }
    objc::release(web);
  });
}

void web_evaluate(Id self, Sel, Id script, const void* done) {
  WebView* view = view_of(self);
  const bool sent = script != nullptr && view != nullptr && view->page != nullptr && view->page->evaluate(utf8_of(script));
  // The helper reports no result, so a handler hears only whether the script was sent.
  complete_later(done, 2, sent ? nullptr : error_of("the script could not be sent to the page"));
}

// History is the browser window's; these follow what it last reported.
signed char web_can_go_back(Id self, Sel) {
  const WebView* view = view_of(self);
  return view != nullptr && view->can_go_back;
}
signed char web_can_go_forward(Id self, Sel) {
  const WebView* view = view_of(self);
  return view != nullptr && view->can_go_forward;
}
Id web_go_back(Id self, Sel) {
  WebView* view = view_of(self);
  if (view != nullptr && view->page != nullptr && view->can_go_back) view->page->go_back();
  return nullptr;
}
Id web_go_forward(Id self, Sel) {
  WebView* view = view_of(self);
  if (view != nullptr && view->page != nullptr && view->can_go_forward) view->page->go_forward();
  return nullptr;
}

// The engine's user agent is only known inside the helper, so the client keeps its own default.
Id web_value_for_key(Id self, Sel, Id key) {
  const std::string name = key != nullptr ? utf8_of(key) : std::string();
  if (name == "URL") return web_url(self, nullptr);
  if (name != "userAgent" && name != "customUserAgent") std::fprintf(stderr, "[nightcap] WKWebView has no value for key %s\n", name.c_str());
  return nullptr;
}

void web_dealloc(Id self, Sel cmd) {
  if (WebView* view = view_of(self)) {
    g_views.erase(self);
    objc::weak_store(&view->navigation_delegate, nullptr);
    objc::weak_store(&view->ui_delegate, nullptr);
    for (Id held : {view->configuration, view->url}) {
      if (held != nullptr) objc::release(held);
    }
    delete view;
  }
  using Dealloc = void (*)(Id, Sel);
  reinterpret_cast<Dealloc>(objc::find_imp(g_web_view->superclass, cmd))(self, cmd);
}

// ---- WebPreferences, the legacy class: the client only turns plug-ins on or off, and there are none.

Id legacy_shared(Id cls, Sel) {
  static Id object = objc::retain(msg(msg(cls, "alloc"), "init"));
  return object;
}
void legacy_set_plugins(Id self, Sel, signed char enabled) { state_slot(self) = reinterpret_cast<void*>(std::intptr_t{enabled != 0}); }
signed char legacy_plugins(Id self, Sel) { return state_slot(self) != nullptr; }

}  // namespace

namespace fnd {

void define_webkit() {
  g_preferences = Builder("WKPreferences", &objc::g_nsobject_class)
                      .ivar("_impl")
                      .method("setValue:forKey:", preferences_set)
                      .method("valueForKey:", preferences_get)
                      .method("dealloc", release_state)
                      .finish();
  g_controller = Builder("WKUserContentController", &objc::g_nsobject_class)
                     .ivar("_impl")
                     .method("addScriptMessageHandler:name:", controller_add)
                     .method("removeScriptMessageHandlerForName:", controller_remove)
                     .method("dealloc", release_state)
                     .finish();
  g_message = Builder("WKScriptMessage", &objc::g_nsobject_class)
                  .ivar("_impl")
                  .method("name", message_name)
                  .method("body", message_body)
                  .method("dealloc", message_dealloc)
                  .finish();
  g_cookie_store = Builder("WKHTTPCookieStore", &objc::g_nsobject_class)
                       .method("setCookie:completionHandler:", cookie_set)
                       .method("deleteCookie:completionHandler:", cookie_delete)
                       .method("getAllCookies:", cookie_all)
                       .finish();
  g_store = Builder("WKWebsiteDataStore", &objc::g_nsobject_class)
                .cmethod("defaultDataStore", shared<&g_store>)
                .method("httpCookieStore", shared<&g_cookie_store>)
                .finish();
  g_configuration = Builder("WKWebViewConfiguration", &objc::g_nsobject_class)
                        .ivar("_impl")
                        .method("init", configuration_init)
                        .method("dealloc", configuration_dealloc)
                        .method("preferences", configuration_preferences)
                        .method("userContentController", configuration_controller)
                        .method("websiteDataStore", shared<&g_store>)
                        .method("applicationNameForUserAgent", configuration_application_name)
                        .method("setApplicationNameForUserAgent:", configuration_set_application_name)
                        .finish();
  g_web_view = Builder("WKWebView", objc::class_named("NSView"))
                   .method("initWithFrame:configuration:", web_init_configured, "@56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48")
                   .method("dealloc", web_dealloc)
                   .method("configuration", web_configuration)
                   .method("navigationDelegate", web_navigation_delegate)
                   .method("setNavigationDelegate:", web_set_navigation_delegate)
                   .method("UIDelegate", web_ui_delegate)
                   .method("setUIDelegate:", web_set_ui_delegate)
                   .method("loadRequest:", web_load)
                   .method("evaluateJavaScript:completionHandler:", web_evaluate)
                   .method("canGoBack", web_can_go_back)
                   .method("canGoForward", web_can_go_forward)
                   .method("goBack", web_go_back)
                   .method("goForward", web_go_forward)
                   .method("URL", web_url)
                   .method("valueForKey:", web_value_for_key)
                   .method("viewDidMoveToWindow", web_moved_to_window)
                   .finish();
  g_frame_info = Builder("WKFrameInfo", &objc::g_nsobject_class)
                     .ivar("_impl")
                     .method("isMainFrame", frame_is_main)
                     .method("request", frame_request)
                     .method("dealloc", release_state)
                     .finish();
  g_navigation_action = Builder("WKNavigationAction", &objc::g_nsobject_class)
                            .ivar("_impl")
                            .method("request", action_request)
                            .method("navigationType", action_type)
                            .method("targetFrame", action_target_frame)
                            .method("sourceFrame", action_source_frame)
                            .method("modifierFlags", action_modifier_flags)
                            .method("buttonNumber", action_button)
                            .method("dealloc", action_dealloc)
                            .finish();
  g_legacy_preferences = Builder("WebPreferences", &objc::g_nsobject_class)
                             .ivar("_impl")
                             .cmethod("standardPreferences", legacy_shared)
                             .method("setPlugInsEnabled:", legacy_set_plugins)
                             .method("arePlugInsEnabled", legacy_plugins)
                             .finish();
}

}  // namespace fnd

namespace webkit {

void set_opener(Opener opener) {
  const std::lock_guard guard(g_lock);
  g_opener = std::move(opener);
  g_default_opener = false;
}

void pump() { pump_all(nullptr); }

}  // namespace webkit

void set_browser_handler(BrowserHandler handler) { g_browser.store(handler); }

loader::HostLibrary make_webkit() {
  ensure_foundation_defined();
  loader::HostLibrary library{std::string(kWebKitInstallName)};
  for (const char* name : {"WKWebView", "WKWebViewConfiguration", "WKPreferences", "WKUserContentController", "WKScriptMessage",
                           "WKWebsiteDataStore", "WKHTTPCookieStore", "WebPreferences", "WKNavigationAction", "WKFrameInfo"}) {
    objc::Class cls = objc::class_named(name);
    define(library, std::string("_OBJC_CLASS_$_") + name, cls);
    define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
  }
  return library;
}

}  // namespace nightcap::darwin
