// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webkit.h"

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

#include "appkit/ak.h"
#include "foundation/fnd.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/dispatch.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/webview/roblox_url.h"
#include "registry.h"
#include "webkit/panel.h"

namespace nightcap::darwin {

void* block_copy(const void* raw);
void block_release(const void* raw);
void ensure_foundation_defined();

namespace {

using namespace fnd;

constexpr const char* kAuthCookieName = ".ROBLOSECURITY";
constexpr const char* kWebKitInstallName = "/System/Library/Frameworks/WebKit.framework/Versions/A/WebKit";

using webview::Control;
using webview::ControlOp;
using webview::Event;
using webview::EventKind;

std::atomic<bool> g_pump_queued{false};
void pump_all(void*);

class Watcher {
public:
    void watch(std::uint64_t page, int fd) {
        if (fd < 0) return;
        const int copy = ::fcntl(fd, F_DUPFD_CLOEXEC, 3);
        if (copy < 0) {
            std::fputs("[nightcap] web view: the page cannot be watched; it is read when pumped\n", stderr);
            return;
        }
        bool start = false;
        {
            const std::lock_guard guard(lock_);
            if (event_fd_ < 0) event_fd_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
            if (event_fd_ < 0) {
                ::close(copy);
                std::fputs("[nightcap] web view: the page cannot be watched; it is read when pumped\n", stderr);
                return;
            }
            fds_[page] = copy;
            start = !running_;
            running_ = true;
        }
        if (start) {
            std::thread([this] { run(); }).detach();
        } else {
            wake();
        }
    }

    void unwatch(std::uint64_t page) {
        {
            const std::lock_guard guard(lock_);
            const auto found = fds_.find(page);
            if (found == fds_.end()) return;
            retired_.push_back(found->second);
            fds_.erase(found);
        }
        wake();
    }

    void pumped() { wake(); }

private:
    void wake() {
        int fd = -1;
        {
            const std::lock_guard guard(lock_);
            fd = event_fd_;
        }
        const std::uint64_t one = 1;
        if (fd >= 0) (void)!::write(fd, &one, sizeof one);
    }

    void run() {
        ::pthread_setname_np(::pthread_self(), "webview-watch");
        std::vector<pollfd> polled;
        for (;;) {
            {
                const std::lock_guard guard(lock_);
                for (int fd : retired_) ::close(fd);
                retired_.clear();
                if (fds_.empty()) {
                    running_ = false;
                    return;
                }
                polled.assign(1, pollfd{event_fd_, POLLIN, 0});
                if (!g_pump_queued.load()) {
                    for (const auto& [page, fd] : fds_) polled.push_back(pollfd{fd, POLLIN, 0});
                }
            }
            if (::poll(polled.data(), polled.size(), -1) < 0) {
                if (errno == EINTR) continue;
                std::fputs("[nightcap] web view: the page watcher stopped; pages are read when pumped\n", stderr);
                const std::lock_guard guard(lock_);
                for (int fd : retired_) ::close(fd);
                retired_.clear();
                running_ = false;
                return;
            }
            if ((polled[0].revents & POLLIN) != 0) {
                std::uint64_t count = 0;
                (void)!::read(polled[0].fd, &count, sizeof count);
            }
            bool readable = false;
            for (std::size_t i = 1; i < polled.size(); ++i) readable = readable || polled[i].revents != 0;
            if (readable && !g_pump_queued.exchange(true)) queue_async_f(main_queue_object(), nullptr, pump_all);
        }
    }

    std::mutex lock_;
    std::unordered_map<std::uint64_t, int> fds_;
    std::vector<int> retired_;
    int event_fd_ = -1;
    bool running_ = false;
};

Watcher& watcher() {
    static Watcher* const instance = new Watcher;
    return *instance;
}

Result<std::unique_ptr<webkit::Page>> open_helper(webview::Start start, UniqueFd display) {
#if NIGHTCAP_HAVE_WEBVIEW
    const std::optional<std::filesystem::path> helper = webview::find_helper(runtime::ProcessEnvironment());
    if (!helper) return fail("nightcap_webview_helper was not found");
    return webview::launch(*helper, std::move(start), std::move(display));
#else
    (void)start, (void)display;
    return fail("this build has no web view helper");
#endif
}

std::string where(const std::string& url) {
    const auto parsed = webview::parse_url(url);
    return "host=" + webview::log_token(parsed && parsed->host ? *parsed->host : std::string_view()) +
           " path=" + webview::log_path(url);
}

constexpr std::uint64_t kDisplayBit = std::uint64_t{1} << 63;

struct WebView {
    Id configuration = nullptr;
    Id navigation_delegate = nullptr, ui_delegate = nullptr;
    Id url = nullptr;
    std::unique_ptr<webkit::Page> page;
    std::unique_ptr<webkit::Panel> panel;
    std::uint64_t page_generation = 0;
    bool ready = false, finish_owed = false;
    bool can_go_back = false, can_go_forward = false;
    // Opened on a nonPersistentDataStore: it gets no sign-in or cookies and reports none.
    bool private_data = false;
    bool allows_link_preview = true;
    // An ad page under set_inert_ads: never opened, its window never shown.
    bool inert = false;
    // Its browser window is shown in place of its AppKit window and holds the game's pointer.
    bool shown = false;
    // Opened while in no window: its browser window stays hidden until the view moves into one.
    bool windowless = false;
};

std::mutex g_lock;
webkit::Opener g_opener = open_helper;
webview::SignIn g_sign_in = webview::SignIn::kRetain;
std::string g_auth_cookie;
std::vector<Id> g_cookies;
std::unordered_map<Id, WebView*> g_views;
std::uint64_t g_page_generations = 0;
std::atomic<bool> g_inert_ads{false};
Class g_configuration, g_preferences, g_controller, g_store, g_cookie_store, g_message, g_web_view,
    g_legacy_preferences, g_navigation_action, g_frame_info, g_security_origin, g_process_pool;
int g_pages_shown = 0;

// The game gets its pointer back once no page is shown over it.
void mark_shown(WebView* view, bool shown) {
    if (view->shown == shown) return;
    view->shown = shown;
    g_pages_shown += shown ? 1 : -1;
    if (g_pages_shown == (shown ? 1 : 0)) appkit_backend().lend_pointer(shown);
}

void drop_page(WebView* view) {
    mark_shown(view, false);
    if (view->page == nullptr) return;
    watcher().unwatch(view->page_generation);
    watcher().unwatch(view->page_generation | kDisplayBit);
    view->page.reset();
    view->panel.reset();
    view->ready = view->finish_owed = false;
}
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
    auto* completion =
        new Completion{block_copy(block), argument != nullptr ? objc::retain(argument) : nullptr, arguments};
    queue_async_f(main_queue_object(), completion, [](void* raw) {
        auto* c = static_cast<Completion*>(raw);
        if (c->arguments == 0)
            call_block<void>(c->block);
        else if (c->arguments == 1)
            call_block<void, Id>(c->block, c->argument);
        else
            call_block<void, Id, Id>(c->block, c->argument, Id{nullptr});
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
    return msg(as_id(objc::class_named("NSError")),
               "errorWithDomain:code:userInfo:", constant_string("WebKitErrorDomain"), std::int64_t{1}, info);
}

// ---- Cookies. One store, as the client only uses the default data store.

std::string text_of(Id cookie, const char* key) {
    Id value = cookie != nullptr ? msg(cookie, key) : nullptr;
    return value != nullptr ? utf8_of(value) : std::string();
}

webview::Cookie cookie_of(Id cookie) {
    return {
        .name = text_of(cookie, "name"),
        .value = text_of(cookie, "value"),
        .domain = text_of(cookie, "domain"),
        .path = text_of(cookie, "path"),
        .secure = msg<signed char>(cookie, "isSecure") != 0};
}

struct Broadcast {
    Control control;
    std::string failure;
};

void broadcast_now(const Broadcast& broadcast) {
    for (auto& [object, view] : g_views) {
        if (view->page != nullptr && !view->private_data && !view->page->send(broadcast.control))
            std::fprintf(stderr, "%s\n", broadcast.failure.c_str());
    }
}

void broadcast(Control control, std::string failure) {
    if (::gettid() == ::getpid()) return broadcast_now({std::move(control), std::move(failure)});
    queue_async_f(main_queue_object(), new Broadcast{std::move(control), std::move(failure)}, [](void* raw) {
        const std::unique_ptr<Broadcast> owned(static_cast<Broadcast*>(raw));
        broadcast_now(*owned);
    });
}

std::string cookie_failure(const webview::Cookie& cookie) {
    return "[nightcap] web view: cookie " + cookie.name + " for " + cookie.domain +
           " is not passed to the browser window";
}

bool same_cookie(Id a, Id b) {
    return text_of(a, "name") == text_of(b, "name") && text_of(a, "domain") == text_of(b, "domain") &&
           text_of(a, "path") == text_of(b, "path");
}

void forget_cookie(Id cookie) {
    for (Id& held : g_cookies) {
        if (!same_cookie(held, cookie)) continue;
        objc::release(held);
        held = nullptr;
    }
    std::erase(g_cookies, nullptr);
}

// A nonPersistentDataStore and its cookie store are marked in their slot; the shared ones stay empty.
bool is_private(Id object) { return object != nullptr && state_slot(object) != nullptr; }
Id mark_private(Id object) {
    state_slot(object) = reinterpret_cast<void*>(std::intptr_t{1});
    return object;
}

void cookie_set(Id self, Sel, Id cookie, const void* done) {
    if (is_private(self)) return complete_later(done, 0);
    if (cookie != nullptr && text_of(cookie, "name") == kAuthCookieName) {
        std::string value = text_of(cookie, "value");
        {
            const std::lock_guard guard(g_lock);
            g_auth_cookie = value;
            g_sign_in = value.empty() ? webview::SignIn::kClear : webview::SignIn::kSet;
        }
        broadcast(value.empty() ? Control::of(ControlOp::kSignInClear) : Control::sign_in_set(std::move(value)),
                  "[nightcap] web view: the sign-in is not passed to the browser window");
    } else if (cookie != nullptr) {
        {
            const std::lock_guard guard(g_lock);
            forget_cookie(cookie);
            g_cookies.push_back(objc::retain(cookie));
        }
        webview::Cookie value = cookie_of(cookie);
        std::string failure = cookie_failure(value);
        broadcast(Control::set_cookie(std::move(value)), std::move(failure));
    }
    complete_later(done, 0);
}

void cookie_delete(Id self, Sel, Id cookie, const void* done) {
    if (is_private(self)) return complete_later(done, 0);
    if (cookie != nullptr && text_of(cookie, "name") == kAuthCookieName) {
        {
            const std::lock_guard guard(g_lock);
            g_auth_cookie.clear();
            g_sign_in = webview::SignIn::kClear;
        }
        broadcast(Control::of(ControlOp::kSignInClear),
                  "[nightcap] web view: the sign-out is not passed to the browser window");
    } else if (cookie != nullptr) {
        {
            const std::lock_guard guard(g_lock);
            forget_cookie(cookie);
        }
        webview::Cookie value = cookie_of(cookie);
        std::string failure = cookie_failure(value);
        broadcast(Control::delete_cookie(std::move(value)), std::move(failure));
    }
    complete_later(done, 0);
}

// Website data lives in the browser window's own profile, so there are no records to list here.
void store_fetch_records(Id, Sel, Id, const void* handler) { complete_later(handler, 1, array_from({})); }

void cookie_all(Id self, Sel, const void* handler) {
    if (is_private(self)) return complete_later(handler, 1, array_from({}));
    std::vector<Id> cookies;
    std::string auth;
    {
        const std::lock_guard guard(g_lock);
        cookies = g_cookies;
        auth = g_auth_cookie;
    }
    if (!auth.empty()) {
        // The NSHTTPCookie property keys by value.
        Id properties = dictionary_from(
            {{constant_string("Name"), constant_string(kAuthCookieName)},
             {constant_string("Value"), string_utf8(auth)},
             {constant_string("Domain"), constant_string(".roblox.com")},
             {constant_string("Path"), constant_string("/")},
             {constant_string("Secure"), constant_string("TRUE")}});
        if (Id cookie = msg(as_id(objc::class_named("NSHTTPCookie")), "cookieWithProperties:", properties))
            cookies.push_back(cookie);
    }
    complete_later(handler, 1, array_from(cookies));
}

template <Class* cls>
Id shared(Id, Sel) {
    static Id object = make_instance(*cls);
    return object;
}

Id store_private(Id, Sel) { return keep(mark_private(make_instance(g_store))); }
signed char store_persistent(Id self, Sel) { return is_private(self) ? 0 : 1; }
Id store_cookies(Id self, Sel cmd) {
    if (!is_private(self)) return shared<&g_cookie_store>(self, cmd);
    static Id cookies = mark_private(make_instance(g_cookie_store));
    return cookies;
}
void store_dealloc(Id self, Sel) {
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// ---- WKPreferences takes any key; the client sets developerExtrasEnabled by KVC.

Id preferences_values(Id self) {
    if (state_slot(self) == nullptr) state_slot(self) = msg(cmsg(g_classes.mutable_dictionary, "alloc"), "init");
    return state<objc::Object>(self);
}
void preferences_set(Id self, Sel, Id value, Id key) {
    if (key == nullptr) return;
    if (value != nullptr)
        msg<void>(preferences_values(self), "setObject:forKey:", value, key);
    else
        msg<void>(preferences_values(self), "removeObjectForKey:", key);
}
Id preferences_get(Id self, Sel, Id key) {
    return key != nullptr ? msg(preferences_values(self), "objectForKey:", key) : nullptr;
}
void release_state(Id self, Sel) {
    if (Id held = state<objc::Object>(self)) objc::release(held);
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// ---- WKUserScript.

struct UserScript {
    Id source = nullptr;
    std::int64_t injection_time = 0;  // WKUserScriptInjectionTimeAtDocumentStart
    bool main_frame_only = true;
};
Id script_init(Id self, Sel, Id source, std::int64_t injection_time, signed char main_frame_only) {
    state_slot(self) =
        new UserScript{source != nullptr ? msg(source, "copy") : nullptr, injection_time, main_frame_only != 0};
    return self;
}
Id script_source(Id self, Sel) { return state<UserScript>(self)->source; }
std::int64_t script_injection_time(Id self, Sel) { return state<UserScript>(self)->injection_time; }
signed char script_main_frame_only(Id self, Sel) { return state<UserScript>(self)->main_frame_only ? 1 : 0; }
void script_dealloc(Id self, Sel) {
    if (UserScript* script = state<UserScript>(self)) {
        if (script->source != nullptr) objc::release(script->source);
        delete script;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// ---- WKUserContentController keeps its handlers by name, strongly, as WebKit does.

struct Controller {
    Id handlers = msg(cmsg(g_classes.mutable_dictionary, "alloc"), "init");
    std::vector<Id> scripts;
};
Controller& controller_of(Id self) {
    if (state_slot(self) == nullptr) state_slot(self) = new Controller;
    return *state<Controller>(self);
}
Id controller_handler(Id controller, Id name) {
    return controller != nullptr ? msg(controller_of(controller).handlers, "objectForKey:", name) : nullptr;
}
void controller_add(Id self, Sel, Id handler, Id name) {
    if (handler == nullptr || name == nullptr) return;
    msg<void>(controller_of(self).handlers, "setObject:forKey:", handler, name);
}
void controller_remove(Id self, Sel, Id name) {
    if (name != nullptr) msg<void>(controller_of(self).handlers, "removeObjectForKey:", name);
}
void controller_add_script(Id self, Sel, Id script) {
    if (script != nullptr) controller_of(self).scripts.push_back(objc::retain(script));
}
void controller_remove_scripts(Id self, Sel) {
    for (Id script : controller_of(self).scripts) objc::release(script);
    controller_of(self).scripts.clear();
}
Id controller_scripts(Id self, Sel) { return array_from(controller_of(self).scripts); }
void controller_dealloc(Id self, Sel) {
    if (Controller* controller = state<Controller>(self)) {
        objc::release(controller->handlers);
        for (Id script : controller->scripts) objc::release(script);
        delete controller;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

struct Message {
    Id name, body, frame = nullptr;
};
Id message_name(Id self, Sel) { return state<Message>(self)->name; }
Id message_body(Id self, Sel) { return state<Message>(self)->body; }
Id message_frame(Id self, Sel) { return state<Message>(self)->frame; }
void message_dealloc(Id self, Sel) {
    if (Message* message = state<Message>(self)) {
        for (Id held : {message->name, message->body, message->frame}) {
            if (held != nullptr) objc::release(held);
        }
        delete message;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}

// ---- WKWebViewConfiguration.

struct Configuration {
    Id preferences = nullptr, controller = nullptr, application_name = nullptr, store = nullptr, pool = nullptr;
    std::optional<std::uint64_t> media_needing_action;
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
        for (Id held :
             {configuration->preferences, configuration->controller, configuration->application_name,
              configuration->store, configuration->pool}) {
            if (held != nullptr) objc::release(held);
        }
        delete configuration;
    }
    state_slot(self) = nullptr;
    objc::instance_dispose(self);
}
Id configuration_preferences(Id self, Sel) { return state<Configuration>(self)->preferences; }
Id configuration_controller(Id self, Sel) { return state<Configuration>(self)->controller; }
void configuration_set_controller(Id self, Sel, Id controller) {
    Configuration* configuration = state<Configuration>(self);
    controller = controller != nullptr ? objc::retain(controller) : make_instance(g_controller);
    if (configuration->controller != nullptr) objc::release(configuration->controller);
    configuration->controller = controller;
}
Id configuration_application_name(Id self, Sel) { return state<Configuration>(self)->application_name; }
Id configuration_store(Id self, Sel cmd) {
    Configuration* configuration = state<Configuration>(self);
    return configuration->store != nullptr ? configuration->store : shared<&g_store>(self, cmd);
}
void configuration_set_store(Id self, Sel, Id store) {
    Configuration* configuration = state<Configuration>(self);
    if (store != nullptr) objc::retain(store);
    if (configuration->store != nullptr) objc::release(configuration->store);
    configuration->store = store;
}
// Every page runs in its own helper process; the pool is kept only for the client to read back.
Id configuration_pool(Id self, Sel cmd) {
    Configuration* configuration = state<Configuration>(self);
    return configuration->pool != nullptr ? configuration->pool : shared<&g_process_pool>(self, cmd);
}
void configuration_set_pool(Id self, Sel, Id pool) {
    Configuration* configuration = state<Configuration>(self);
    if (pool != nullptr) objc::retain(pool);
    if (configuration->pool != nullptr) objc::release(configuration->pool);
    configuration->pool = pool;
}
std::uint64_t configuration_media_needing_action(Id self, Sel) {
    return state<Configuration>(self)->media_needing_action.value_or(~std::uint64_t{0});
}
void configuration_set_media_needing_action(Id self, Sel, std::uint64_t types) {
    state<Configuration>(self)->media_needing_action = types;
}
// Pages may open windows on their own already; the value is kept for the client to read back.
void preferences_set_open_windows(Id self, Sel, signed char allowed) {
    msg<void>(preferences_values(self),
              "setObject:forKey:", msg(as_id(objc::class_named("NSNumber")), "numberWithBool:", allowed),
              constant_string("javaScriptCanOpenWindowsAutomatically"));
}
signed char preferences_open_windows(Id self, Sel) {
    Id value = msg(preferences_values(self), "objectForKey:", constant_string("javaScriptCanOpenWindowsAutomatically"));
    return value == nullptr || msg<signed char>(value, "boolValue") != 0;
}
// The browser window appends this to its engine's user agent when it opens.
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

// The helper reports no document-start point, so start scripts run at commit and end scripts at finish.
void inject_scripts(WebView* view, std::int64_t injection_time) {
    if (view->page == nullptr || view->configuration == nullptr) return;
    Id controller = state<Configuration>(view->configuration)->controller;
    if (controller == nullptr) return;
    for (Id script : controller_of(controller).scripts) {
        const UserScript* user = state<UserScript>(script);
        if (user != nullptr && user->source != nullptr && user->injection_time == injection_time)
            view->page->send(Control::evaluate(utf8_of(user->source)));
    }
}

void navigated(Id self, WebView* view, const Event& event) {
    using Stage = webview::NavigationStage;
    announce(self, "canGoBack", view->can_go_back, event.state.can_go_back);
    announce(self, "canGoForward", view->can_go_forward, event.state.can_go_forward);
    if (!event.state.url.empty()) set_url(self, view, event.state.url);
    if (event.state.stage == Stage::kFinished) {
        inject_scripts(view, 1);
        // Sent once the browser window is up: the client takes its spinner down and refreshes its back button there.
        view->finish_owed = true;
        return;
    }
    Id delegate = objc::weak_load_retained(&view->navigation_delegate);
    switch (event.state.stage) {
    case Stage::kCommitted:
        inject_scripts(view, 0);
        if (responds(delegate, "webView:didCommitNavigation:"))
            msg<void>(delegate, "webView:didCommitNavigation:", self, Id{nullptr});
        break;
    case Stage::kFailed:
        if (responds(delegate, "webView:didFailNavigation:withError:")) {
            msg<void>(delegate, "webView:didFailNavigation:withError:", self, Id{nullptr},
                      error_of("the page could not be loaded"));
        }
        break;
    case Stage::kFailedProvisional:
        if (responds(delegate, "webView:didFailProvisionalNavigation:withError:")) {
            msg<void>(delegate, "webView:didFailProvisionalNavigation:withError:", self, Id{nullptr},
                      error_of("the page could not be loaded"));
        }
        break;
    case Stage::kFinished: break;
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

// WKSecurityOrigin of a frame, read from its request's URL; the port is 0 when it is the scheme's default.
Id frame_origin(Id self, Sel) {
    Id request = state<objc::Object>(self);
    Id url = request != nullptr ? msg(request, "URL") : nullptr;
    if (url == nullptr) return nullptr;
    Id origin = make_instance(g_security_origin);
    state_slot(origin) = objc::retain(url);
    return keep(origin);
}
Id origin_protocol(Id self, Sel) { return msg(state<objc::Object>(self), "scheme"); }
Id origin_host(Id self, Sel) { return msg(state<objc::Object>(self), "host"); }
std::int64_t origin_port(Id self, Sel) {
    Id port = msg(state<objc::Object>(self), "port");
    return port != nullptr ? msg<std::int64_t>(port, "longLongValue") : 0;
}

Id make_frame(Id request) {
    Id frame = make_instance(g_frame_info);
    state_slot(frame) = objc::retain(request);
    return frame;
}

std::int64_t navigation_type_of(webview::NavigationType type) {
    switch (type) {
    case webview::NavigationType::kLinkClicked: return 0;
    case webview::NavigationType::kFormSubmitted: return 1;
    case webview::NavigationType::kBackForward: return 2;
    case webview::NavigationType::kReload: return 3;
    case webview::NavigationType::kFormResubmitted: return 4;
    case webview::NavigationType::kOther: break;
    }
    return -1;
}

std::uint64_t mac_modifier_flags(std::uint8_t modifiers) {
    std::uint64_t flags = 0;
    if ((modifiers & webview::kShift) != 0) flags |= 1 << 17;
    if ((modifiers & webview::kControl) != 0) flags |= 1 << 18;
    if ((modifiers & webview::kAlt) != 0) flags |= 1 << 19;
    if ((modifiers & webview::kSuper) != 0) flags |= 1 << 20;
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

Id make_action(const Event& event, Id source_url) {
    Id url = msg(as_id(objc::class_named("NSURL")), "URLWithString:", string_utf8(event.request.url));
    Id request = url != nullptr ? msg(as_id(objc::class_named("NSURLRequest")), "requestWithURL:", url) : nullptr;
    if (request == nullptr) return nullptr;
    auto* action = new NavigationAction;
    action->request = objc::retain(request);
    action->type = navigation_type_of(event.request.type);
    action->button = mac_button_number(event.request.button);
    action->modifier_flags = mac_modifier_flags(event.request.modifiers);
    Id source =
        source_url != nullptr ? msg(as_id(objc::class_named("NSURLRequest")), "requestWithURL:", source_url) : nullptr;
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
        if (!view->page->send(Control::decide(to.id, decision->allow))) {
            std::fprintf(stderr, "[nightcap] web view: navigation %u could not be answered; the browser decides it\n",
                         to.id);
        }
    });
}

void policy_answered(void* block, std::int64_t policy) {
    auto* answer = static_cast<PolicyAnswer*>(host_block_context(block));
    if (answer == nullptr) return;
    const std::uint32_t id = answer->target.id;
    if (answer->answered.exchange(true)) {
        std::fprintf(stderr, "[nightcap] web view: navigation %u was answered twice; the second answer is ignored\n",
                     id);
        return;
    }
    bool allow = true;
    switch (policy) {
    case 0: allow = false; break;
    case 1:
    case 3: break;
    case 2:
        allow = false;
        std::fprintf(stderr, "[nightcap] web view: navigation %u asked to download, which the browser does not offer\n",
                     id);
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
    std::fprintf(stderr, "[nightcap] web view: the client released navigation %u unanswered; allowed\n",
                 answer->target.id);
    send_decision(answer->target, true);
}

constexpr const char* kDecide = "webView:decidePolicyForNavigationAction:decisionHandler:";

bool client_decides(WebView* view) {
    Id delegate = objc::weak_load_retained(&view->navigation_delegate);
    const bool decides = responds(delegate, kDecide);
    if (delegate != nullptr) objc::release(delegate);
    return decides;
}

void tell_navigation_policy(WebView* view) {
    if (view->page == nullptr) return;
    if (!view->page->send(Control::navigation_policy(client_decides(view)))) {
        std::fputs("[nightcap] web view: the browser was not told whether the client decides navigations\n", stderr);
    }
}

void ask_policy(Id self, WebView* view, const Event& event) {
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
            std::fprintf(stderr, "[nightcap] web view: navigation %u has an unreadable URL; the browser decides it\n",
                         id);
        }
        if (!view->page->send(Control::decide(id, true))) {
            std::fprintf(stderr, "[nightcap] web view: navigation %u could not be answered; the browser decides it\n",
                         id);
        }
    }
    if (action != nullptr) objc::release(action);
    if (delegate != nullptr) objc::release(delegate);
}

// The running client relaunches itself for a roblox-player link but joins a roblox:// deeplink
// in place. Returns whether it joins in place, so the web view can close.
bool join_in_app(const std::string& link) {
    const std::optional<std::string> deeplink = webview::in_app_join_link(link);
    std::fprintf(stderr, "[nightcap] web view: the page's join link was handed to the game%s\n",
                 deeplink ? "" : "; the client restarts to join it");
    ak::open_in_app(deeplink.value_or(link), "webview");
    return deeplink.has_value();
}

void deliver(Id self, WebView* view, const Event& event) {
    switch (event.kind) {
    case EventKind::kNavigationRequest: ask_policy(self, view, event); break;
    case EventKind::kLaunchLink:
        if (webview::is_launch_link(event.text) && join_in_app(event.text))
            view->page->send(Control::of(ControlOp::kClose));
        break;
    case EventKind::kReady: view->ready = true; break;
    case EventKind::kNavigationState: navigated(self, view, event); break;
    case EventKind::kSignIn: {
        if (view->private_data) break;
        const std::lock_guard guard(g_lock);
        g_auth_cookie = event.text;
        g_sign_in = webview::SignIn::kSet;
        break;
    }
    case EventKind::kSignedOut: {
        if (view->private_data) break;
        const std::lock_guard guard(g_lock);
        g_auth_cookie.clear();
        if (g_sign_in != webview::SignIn::kClear) g_sign_in = webview::SignIn::kRetain;
        break;
    }
    case EventKind::kWebProcessTerminated: {
        std::fputs("[nightcap] web view: the page's web process ended\n", stderr);
        Id delegate = objc::weak_load_retained(&view->navigation_delegate);
        if (responds(delegate, "webViewWebContentProcessDidTerminate:"))
            msg<void>(delegate, "webViewWebContentProcessDidTerminate:", self);
        if (delegate != nullptr) objc::release(delegate);
        break;
    }
    case EventKind::kHybridCommand: {
        Id controller =
            view->configuration != nullptr ? state<Configuration>(view->configuration)->controller : nullptr;
        Id name = constant_string("RobloxWKHybrid");
        Id handler = controller_handler(controller, name);
        if (handler == nullptr) break;
        Id message = make_instance(g_message);
        Id body = dictionary_from({{constant_string("command"), string_utf8(event.text)}});
        state_slot(message) = new Message{objc::retain(name), objc::retain(body)};
        msg<void>(handler, "userContentController:didReceiveScriptMessage:", controller, message);
        objc::release(message);
        break;
    }
    case EventKind::kAdMessage: {
        Id controller =
            view->configuration != nullptr ? state<Configuration>(view->configuration)->controller : nullptr;
        Id name = constant_string("RobloxAdPlayer");
        Id handler = controller_handler(controller, name);
        Id request = view->url != nullptr ? msg(as_id(objc::class_named("NSURLRequest")), "requestWithURL:", view->url)
                                          : nullptr;
        if (handler == nullptr || request == nullptr) break;
        Id message = make_instance(g_message);
        state_slot(message) =
            new Message{objc::retain(name), objc::retain(string_utf8(event.text)), make_frame(request)};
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
    if (view->panel != nullptr) view->panel->dispatch();
    for (const Event& event : view->page->drain()) {
        deliver(self, view, event);
        if ((view = view_of(self)) == nullptr || view->page == nullptr) break;
    }
    view = view_of(self);
    if (view != nullptr && view->page != nullptr) {
        Id delegate = objc::weak_load_retained(&view->navigation_delegate);
        if (!view->page->running()) {
            drop_page(view);
            announce(self, "canGoBack", view->can_go_back, false);
            announce(self, "canGoForward", view->can_go_forward, false);
            if (responds(delegate, "closeButtonAction:"))
                msg<void>(delegate, "closeButtonAction:", self);
            else if (responds(delegate, "webViewWebContentProcessDidTerminate:"))
                msg<void>(delegate, "webViewWebContentProcessDidTerminate:", self);
        } else if (view->ready && view->finish_owed) {
            // The client takes its spinner down here.
            view->finish_owed = false;
            if (responds(delegate, "webView:didFinishNavigation:"))
                msg<void>(delegate, "webView:didFinishNavigation:", self, Id{nullptr});
        }
        if (delegate != nullptr) objc::release(delegate);
    }
    objc::release(self);
}

void pump_all(void*) {
    std::vector<Id> views;
    for (const auto& [object, view] : g_views) {
        if (view->page != nullptr) views.push_back(object);
    }
    for (Id object : views) pump_view(object);
    g_pump_queued.store(false);
    watcher().pumped();
}

Id web_init_configured(Id self, Sel, ak::Rect frame, Id configuration) {
    self = msg<Id, ak::Rect>(self, "initWithFrame:", frame);
    if (self != nullptr && is_kind(configuration, g_configuration))
        view_made(self)->configuration = objc::retain(configuration);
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
Id web_navigation_delegate(Id self, Sel) {
    return keep(objc::weak_load_retained(&view_made(self)->navigation_delegate));
}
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
    if (webview::is_launch_link(url)) {
        WebView* view = view_of(self);
        if (join_in_app(url) && view != nullptr && view->page != nullptr)
            view->page->send(Control::of(ControlOp::kClose));
    } else if (url.starts_with("https://") || url.starts_with("http://")) {
        const bool opened = ak::open_in_browser(url);
        std::fprintf(stderr, "[nightcap] web view: %s %s in the desktop browser\n",
                     opened ? "opened" : "could not open", host_of(url).c_str());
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

// The client's ad player registers this handler; nothing else does.
bool is_ad_page(const WebView* view) {
    if (view->configuration == nullptr) return false;
    const Configuration* configuration = state<Configuration>(view->configuration);
    return controller_handler(configuration->controller, constant_string("RobloxAdPlayer")) != nullptr;
}

// Studio's panels. Without a panel's display their page stays hidden: a free window over the editor would end the page
// when closed.
bool in_qt_window(Id window) {
    return is_kind(window, objc::class_named("QNSWindow")) || is_kind(window, objc::class_named("QNSPanel"));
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
    view->inert = g_inert_ads.load(std::memory_order_relaxed) && is_ad_page(view);
    if (view->inert) {
        drop_page(view);
        // Fails the load as WebKit would, after loadRequest: returns, so the ad player gives up at once.
        queue_async_f(main_queue_object(), objc::retain(self), [](void* raw) {
            Id web = static_cast<Id>(raw);
            if (WebView* inert = view_of(web); inert != nullptr && inert->inert)
                fail_load(web, inert, "ads are inert; the ad page is not opened");
            objc::release(web);
        });
        return nullptr;
    }
    if (view->page != nullptr && view->page->running()) {
        if (const auto allowed = webview::validate_host_url(text); !allowed) {
            fail_load(self, view, allowed.error().message);
            hand_off(self, text);
            return nullptr;
        }
        if (view->page->send(Control::load_url(text))) return nullptr;
        std::fprintf(stderr, "[nightcap] web view: the browser window refused %s; opening a new one\n",
                     where(text).c_str());
    }
    drop_page(view);
    webview::Start start{.url = text, .host_decides_navigation = client_decides(view)};
    view->private_data = false;
    // A window showing only this view waits for orderFront:, which places the page and shows it. A view in no
    // window shows nothing, as on a Mac, until it moves into one.
    Id window = msg(self, "window");
    const bool hosted = window != nullptr && msg(window, "contentView") == self;
    UniqueFd display;
    if (host_displays() && (window == nullptr || in_qt_window(window))) {
        if (auto panel = webkit::Panel::open(self)) {
            view->panel = std::move(*panel);
            display = view->panel->take_client();
            start.panel = true;
        } else {
            std::fprintf(stderr, "[nightcap] web view: %s\n", panel.error().message.c_str());
        }
    }
    start.hidden = !start.panel && (window == nullptr || hosted || in_qt_window(window));
    view->windowless = window == nullptr && !start.panel;
    if (view->configuration != nullptr) {
        const Configuration* configuration = state<Configuration>(view->configuration);
        view->private_data = start.private_data = is_private(configuration->store);
        start.autoplay = configuration->media_needing_action == std::uint64_t{0};
        start.ad_messages = is_ad_page(view);
        if (Id name = configuration->application_name) {
            start.application_name = utf8_of(name);
            if (!webview::is_application_name(start.application_name)) {
                std::fputs("[nightcap] web view: the client's user agent name is not passed to the browser window\n",
                           stderr);
                start.application_name.clear();
            }
        }
    }
    webkit::Opener opener;
    std::vector<webview::Cookie> cookies;
    {
        const std::lock_guard guard(g_lock);
        opener = g_opener;
    }
    if (!view->private_data) {
        const std::lock_guard guard(g_lock);
        start.sign_in = g_sign_in;
        if (g_sign_in == webview::SignIn::kSet) start.sign_in_value = g_auth_cookie;
        for (Id cookie : g_cookies) cookies.push_back(cookie_of(cookie));
    }
    if (start.sign_in == webview::SignIn::kSet && !webview::is_sign_in_value(start.sign_in_value)) {
        std::fputs("[nightcap] web view: the sign-in is not passed to the browser window\n", stderr);
        start.sign_in = webview::SignIn::kRetain;
        start.sign_in_value.clear();
    }
    for (webview::Cookie& cookie : cookies) {
        if (start.page_cookies.size() < webview::kMaxPageCookies && webview::encode_cookie(cookie)) {
            start.page_cookies.push_back(std::move(cookie));
        } else {
            std::fprintf(stderr, "[nightcap] web view: cookie %s for %s is not passed to the browser window\n",
                         cookie.name.c_str(), cookie.domain.c_str());
        }
    }
    Result<std::unique_ptr<webkit::Page>> opened =
        opener ? opener(std::move(start), std::move(display)) : fail("no browser window could be opened");
    view->page_generation = ++g_page_generations;
    if (opened && *opened != nullptr) {
        view->page = std::move(*opened);
        watcher().watch(view->page_generation, view->page->wake_fd());
        if (view->panel != nullptr) watcher().watch(view->page_generation | kDisplayBit, view->panel->wake_fd());
        if (hosted && msg<signed char>(window, "isVisible") != 0) msg<void>(window, "orderFront:", nullptr);
        return nullptr;
    }
    view->panel.reset();
    fail_load(self, view, !opened ? opened.error().message : std::string("no browser window could be opened"));
    hand_off(self, text);
    return nullptr;
}

void web_moved_to_window(Id self, Sel) {
    WebView* moved = view_of(self);
    if (moved == nullptr || moved->page == nullptr) return;
    if (Id window = msg(self, "window"); window != nullptr) {
        if (!moved->windowless) return;
        moved->windowless = false;
        if (in_qt_window(window)) return;
        if (msg(window, "contentView") != self) {
            if (!moved->page->send(Control::show_window(true)))
                std::fputs("[nightcap] web view: the browser window could not be shown or hidden\n", stderr);
        } else if (msg<signed char>(window, "isVisible") != 0) {
            msg<void>(window, "orderFront:", nullptr);
        }
        return;
    }
    queue_async_f(main_queue_object(), objc::retain(self), [](void* raw) {
        Id web = static_cast<Id>(raw);
        WebView* view = view_of(web);
        if (view != nullptr && view->page != nullptr && msg(web, "window") == nullptr) {
            view->page->close();
            drop_page(view);
        }
        objc::release(web);
    });
}

Id web_stop_loading(Id self, Sel) {
    WebView* view = view_of(self);
    if (view != nullptr && view->page != nullptr) view->page->send(Control::of(ControlOp::kStopLoading));
    return nullptr;
}
// The browser window has no link previews; the setting is kept for the client to read back.
void web_set_allows_link_preview(Id self, Sel, signed char allowed) {
    view_made(self)->allows_link_preview = allowed != 0;
}
signed char web_allows_link_preview(Id self, Sel) { return view_made(self)->allows_link_preview; }

// A window whose content view is a web view shows as the page's browser window, which follows its ordering.
bool show_hosted_window(Id window, bool shown) {
    Id content = window != nullptr ? msg(window, "contentView") : nullptr;
    WebView* view = content != nullptr && is_kind(content, g_web_view) ? view_of(content) : nullptr;
    if (view == nullptr || view->panel != nullptr || (view->page == nullptr && !view->inert)) return false;
    if (view->inert) return true;
    if (shown) {
        if (const std::optional<ak::ParentSurface> parent = ak::parent_surface(window);
            parent && !view->page->send(Control::set_parent({parent->width, parent->height, parent->handle})))
            std::fputs("[nightcap] web view: the browser window could not be placed on the game window\n", stderr);
    }
    if (!view->page->send(Control::show_window(shown)))
        std::fputs("[nightcap] web view: the browser window could not be shown or hidden\n", stderr);
    mark_shown(view, shown);
    return true;
}

void web_evaluate(Id self, Sel, Id script, const void* done) {
    WebView* view = view_of(self);
    const bool sent = view != nullptr && (view->inert || (script != nullptr && view->page != nullptr &&
                                                          view->page->send(Control::evaluate(utf8_of(script)))));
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
    if (view != nullptr && view->page != nullptr && view->can_go_back)
        view->page->send(Control::of(ControlOp::kGoBack));
    return nullptr;
}
Id web_go_forward(Id self, Sel) {
    WebView* view = view_of(self);
    if (view != nullptr && view->page != nullptr && view->can_go_forward)
        view->page->send(Control::of(ControlOp::kGoForward));
    return nullptr;
}

// The engine's user agent is only known inside the helper, so the client keeps its own default.
Id web_value_for_key(Id self, Sel, Id key) {
    const std::string name = key != nullptr ? utf8_of(key) : std::string();
    if (name == "URL") return web_url(self, nullptr);
    if (name != "userAgent" && name != "customUserAgent")
        std::fprintf(stderr, "[nightcap] WKWebView has no value for key %s\n", name.c_str());
    return nullptr;
}

// The browser helper paints a page's background, so drawsBackground has nothing to change.
void web_set_value_for_key(Id, Sel, Id, Id key) {
    const std::string name = key != nullptr ? utf8_of(key) : std::string();
    if (name != "drawsBackground") std::fprintf(stderr, "[nightcap] WKWebView ignores key %s\n", name.c_str());
}

void web_dealloc(Id self, Sel cmd) {
    if (WebView* view = view_of(self)) {
        g_views.erase(self);
        drop_page(view);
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
void legacy_set_plugins(Id self, Sel, signed char enabled) {
    state_slot(self) = reinterpret_cast<void*>(std::intptr_t{enabled != 0});
}
signed char legacy_plugins(Id self, Sel) { return state_slot(self) != nullptr; }

}  // namespace

namespace fnd {

void define_webkit() {
    g_preferences = Builder("WKPreferences", &objc::g_nsobject_class)
                        .ivar("_impl")
                        .method("setValue:forKey:", preferences_set)
                        .method("valueForKey:", preferences_get)
                        .method("setJavaScriptCanOpenWindowsAutomatically:", preferences_set_open_windows)
                        .method("javaScriptCanOpenWindowsAutomatically", preferences_open_windows)
                        .method("dealloc", release_state)
                        .finish();
    g_controller = Builder("WKUserContentController", &objc::g_nsobject_class)
                       .ivar("_impl")
                       .method("addScriptMessageHandler:name:", controller_add)
                       .method("removeScriptMessageHandlerForName:", controller_remove)
                       .method("addUserScript:", controller_add_script)
                       .method("removeAllUserScripts", controller_remove_scripts)
                       .method("userScripts", controller_scripts)
                       .method("dealloc", controller_dealloc)
                       .finish();
    Builder("WKUserScript", &objc::g_nsobject_class)
        .ivar("_impl")
        .method("initWithSource:injectionTime:forMainFrameOnly:", script_init)
        .method("source", script_source)
        .method("injectionTime", script_injection_time)
        .method("isForMainFrameOnly", script_main_frame_only)
        .method("dealloc", script_dealloc)
        .finish();
    g_process_pool = Builder("WKProcessPool", &objc::g_nsobject_class).finish();
    g_message = Builder("WKScriptMessage", &objc::g_nsobject_class)
                    .ivar("_impl")
                    .method("name", message_name)
                    .method("body", message_body)
                    .method("frameInfo", message_frame)
                    .method("dealloc", message_dealloc)
                    .finish();
    g_cookie_store = Builder("WKHTTPCookieStore", &objc::g_nsobject_class)
                         .ivar("_impl")
                         .method("setCookie:completionHandler:", cookie_set)
                         .method("deleteCookie:completionHandler:", cookie_delete)
                         .method("getAllCookies:", cookie_all)
                         .finish();
    g_store = Builder("WKWebsiteDataStore", &objc::g_nsobject_class)
                  .ivar("_impl")
                  .cmethod("defaultDataStore", shared<&g_store>)
                  .cmethod("nonPersistentDataStore", store_private)
                  .method("isPersistent", store_persistent)
                  .method("httpCookieStore", store_cookies)
                  .method("fetchDataRecordsOfTypes:completionHandler:", store_fetch_records)
                  .method("dealloc", store_dealloc)
                  .finish();
    g_configuration =
        Builder("WKWebViewConfiguration", &objc::g_nsobject_class)
            .ivar("_impl")
            .method("init", configuration_init)
            .method("dealloc", configuration_dealloc)
            .method("preferences", configuration_preferences)
            .method("userContentController", configuration_controller)
            .method("setUserContentController:", configuration_set_controller)
            .method("websiteDataStore", configuration_store)
            .method("setWebsiteDataStore:", configuration_set_store)
            .method("processPool", configuration_pool)
            .method("setProcessPool:", configuration_set_pool)
            .method("mediaTypesRequiringUserActionForPlayback", configuration_media_needing_action)
            .method("setMediaTypesRequiringUserActionForPlayback:", configuration_set_media_needing_action)
            .method("applicationNameForUserAgent", configuration_application_name)
            .method("setApplicationNameForUserAgent:", configuration_set_application_name)
            .finish();
    g_web_view =
        Builder("WKWebView", objc::class_named("NSView"))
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
            .method("setValue:forKey:", web_set_value_for_key)
            .method("viewDidMoveToWindow", web_moved_to_window)
            .method("stopLoading", web_stop_loading)
            .method("setAllowsLinkPreview:", web_set_allows_link_preview)
            .method("allowsLinkPreview", web_allows_link_preview)
            .finish();
    ak::set_hosted_window_handler(show_hosted_window);
    g_frame_info = Builder("WKFrameInfo", &objc::g_nsobject_class)
                       .ivar("_impl")
                       .method("isMainFrame", frame_is_main)
                       .method("request", frame_request)
                       .method("securityOrigin", frame_origin)
                       .method("dealloc", release_state)
                       .finish();
    g_security_origin = Builder("WKSecurityOrigin", &objc::g_nsobject_class)
                            .ivar("_impl")
                            .method("protocol", origin_protocol)
                            .method("host", origin_host)
                            .method("port", origin_port)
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
}

void pump() { pump_all(nullptr); }

}  // namespace webkit

void set_browser_handler(BrowserHandler handler) { g_browser.store(handler); }
void set_inert_ads(bool inert) { g_inert_ads.store(inert, std::memory_order_relaxed); }

namespace ak {

bool open_in_browser(const std::string& url) {
    const BrowserHandler browser = g_browser.load();
    return browser != nullptr && browser(url);
}

}

loader::HostLibrary make_webkit() {
    ensure_foundation_defined();
    loader::HostLibrary library{std::string(kWebKitInstallName)};
    for (const char* name :
         {"WKWebView", "WKWebViewConfiguration", "WKPreferences", "WKUserContentController", "WKScriptMessage",
          "WKWebsiteDataStore", "WKHTTPCookieStore", "WebPreferences", "WKNavigationAction", "WKFrameInfo",
          "WKSecurityOrigin", "WKUserScript", "WKProcessPool"}) {
        objc::Class cls = objc::class_named(name);
        define(library, std::string("_OBJC_CLASS_$_") + name, cls);
        define(library, std::string("_OBJC_METACLASS_$_") + name, cls->isa);
    }
    static Id cookies = constant_string("WKWebsiteDataTypeCookies");
    define(library, "_WKWebsiteDataTypeCookies", &cookies);
    return library;
}

}  // namespace nightcap::darwin
