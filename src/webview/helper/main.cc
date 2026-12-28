// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <glib-unix.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "cookie_sync.h"
#include "helper/context.h"
#include "helper/policy.h"
#include "helper/session.h"
#include "helper/surface.h"
#include "privileges.h"

#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/wayland/gdkwayland.h>
#endif

extern char** environ;

namespace nightcap::webview {

namespace {

// Like a macOS child window: no frame, the game window's size, kept on it by the compositor. Needs
// Wayland's xdg-foreign; elsewhere the page keeps its own framed window.
void attach_to_parent(Surface& surface, const ParentWindow& parent) {
#ifdef GDK_WINDOWING_WAYLAND
    GtkWidget* widget = GTK_WIDGET(surface.window);
    if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(widget))) {
        const bool decorated = gtk_window_get_decorated(surface.window);
        if (!gtk_widget_get_realized(widget)) {
            gtk_window_set_decorated(surface.window, FALSE);
            gtk_window_set_default_size(surface.window, parent.width, parent.height);
            gtk_widget_realize(widget);
        }
        GdkSurface* native = gtk_native_get_surface(GTK_NATIVE(surface.window));
        if (native != nullptr && GDK_IS_TOPLEVEL(native) &&
            gdk_wayland_toplevel_set_transient_for_exported(GDK_TOPLEVEL(native), parent.handle.c_str())) {
            std::fprintf(stderr, "[webview] window sits on the game window (%dx%d)\n", parent.width, parent.height);
            return;
        }
        gtk_window_set_decorated(surface.window, decorated);
        std::fputs("[webview] the compositor refused the game window as parent; the page keeps its own window\n",
                   stderr);
        return;
    }
#endif
    (void)surface, (void)parent;
    std::fputs("[webview] no Wayland parent window here; the page keeps its own window\n", stderr);
}

}

void Context::terminate(const char* reason) {
    if (terminating || application == nullptr) return;
    terminating = true;
    std::fprintf(stderr, "[webview] %s; closing WebKit surfaces\n", reason);
    cancel_held_navigations(*this);
    for (const auto& surface : surfaces) {
        if (surface->window != nullptr) gtk_window_destroy(surface->window);
    }
    g_application_quit(G_APPLICATION(application));
}

bool Context::send(const Event& event, const char* failure) {
    if (link.queue(event)) return true;
    std::fprintf(stderr, "%s\n", failure);
    return false;
}

namespace {

std::optional<std::string> read_request() {
    std::string bytes;
    char buffer[65536];
    for (;;) {
        const ssize_t got = ::read(STDIN_FILENO, buffer, sizeof buffer);
        if (got == 0) return bytes;
        if (got < 0 && errno == EINTR) continue;
        if (got < 0 || bytes.size() + static_cast<std::size_t>(got) > kMaxStartBytes) {
            wipe(bytes);
            return std::nullopt;
        }
        bytes.append(buffer, static_cast<std::size_t>(got));
    }
}

bool replace_stdin() {
    const int null = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (null < 0) return false;
    const bool ok = ::dup2(null, STDIN_FILENO) == STDIN_FILENO;
    ::close(null);
    return ok;
}

bool prepare_channel() {
    int type = 0;
    socklen_t size = sizeof type;
    if (::getsockopt(kChannelFd, SOL_SOCKET, SO_TYPE, &type, &size) != 0 || type != SOCK_SEQPACKET) return false;
    const int flags = ::fcntl(kChannelFd, F_GETFL);
    return flags >= 0 && ::fcntl(kChannelFd, F_SETFL, flags | O_NONBLOCK) == 0 &&
           ::fcntl(kChannelFd, F_SETFD, FD_CLOEXEC) == 0;
}

std::optional<std::string> kernel_version() {
    const int fd = ::open("/proc/version", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return std::nullopt;
    char buffer[512];
    const ssize_t got = ::read(fd, buffer, sizeof buffer);
    ::close(fd);
    if (got < 0) return std::nullopt;
    return std::string(buffer, static_cast<std::size_t>(got));
}

EnvironmentMap process_environment() {
    EnvironmentMap out;
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        const std::string_view text(*entry);
        const std::size_t equals = text.find('=');
        if (equals != std::string_view::npos)
            out.emplace(std::string(text.substr(0, equals)), std::string(text.substr(equals + 1)));
    }
    return out;
}

bool apply_environment(const HostEnvironment& environment) {
    for (const auto& [name, value] : environment.changes) {
        if (::setenv(name.c_str(), value.c_str(), 1) != 0) {
            std::fprintf(stderr, "[webview] could not configure %s: %s\n", name.c_str(), std::strerror(errno));
            return false;
        }
    }
    if (environment.sandbox_disabled) {
        std::fputs(
            "[webview] FreeBSD Linuxulator detected; WebKit sandbox disabled because Bubblewrap requires Linux kernel "
            "support\n",
            stderr);
    }
    return true;
}

WebKitWebView* primary_view(Context& context, const char* what) {
    if (context.primary != nullptr && context.primary->view != nullptr && !context.terminating)
        return context.primary->view;
    std::fprintf(stderr, "[webview] rejected %s control without a valid surface\n", what);
    return nullptr;
}

void on_script_done(GObject* source, GAsyncResult* result, gpointer) {
    GError* error = nullptr;
    JSCValue* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(source), result, &error);
    if (value != nullptr) g_object_unref(value);
    if (error == nullptr) {
        std::fputs("[webview] controlled JavaScript completed\n", stderr);
        return;
    }
    std::fprintf(stderr, "[webview] controlled JavaScript failed domain=%s code=%d\n", g_quark_to_string(error->domain),
                 error->code);
    g_error_free(error);
}

void dispatch(Context& context, Control control) {
    switch (control.op) {
    case ControlOp::kLoadUrl: run_cookie_actions(context, context.cookies.load_url(std::move(control.text))); break;
    case ControlOp::kEvaluateJavaScript:
        if (WebKitWebView* view = primary_view(context, "JavaScript")) {
            webkit_web_view_evaluate_javascript(view, control.text.c_str(), static_cast<gssize>(control.text.size()),
                                                nullptr, nullptr, nullptr, on_script_done, nullptr);
        }
        break;
    case ControlOp::kClose: context.terminate("control close received"); break;
    case ControlOp::kSignInSet:
        run_cookie_actions(context, context.cookies.sign_in(SignIn::kSet, std::move(control.text)));
        break;
    case ControlOp::kSignInRetain: run_cookie_actions(context, context.cookies.sign_in(SignIn::kRetain, {})); break;
    case ControlOp::kSignInClear: run_cookie_actions(context, context.cookies.sign_in(SignIn::kClear, {})); break;
    case ControlOp::kGoBack:
        if (WebKitWebView* view = primary_view(context, "history")) {
            if (webkit_web_view_can_go_back(view)) webkit_web_view_go_back(view);
        }
        break;
    case ControlOp::kGoForward:
        if (WebKitWebView* view = primary_view(context, "history")) {
            if (webkit_web_view_can_go_forward(view)) webkit_web_view_go_forward(view);
        }
        break;
    case ControlOp::kSetCookie: run_cookie_actions(context, context.cookies.page_cookie(control.cookie, true)); break;
    case ControlOp::kDeleteCookie:
        run_cookie_actions(context, context.cookies.page_cookie(control.cookie, false));
        break;
    case ControlOp::kDecideNavigation: answer_navigation(context, control.decision); break;
    case ControlOp::kSetNavigationPolicy:
        context.host_decides = control.flag;
        std::fprintf(stderr, "[webview] the client %s Roblox navigations\n",
                     control.flag ? "decides" : "does not decide");
        break;
    case ControlOp::kShowWindow:
        if (primary_view(context, "window") != nullptr) {
            if (control.flag)
                gtk_window_present(context.primary->window);
            else
                gtk_widget_set_visible(GTK_WIDGET(context.primary->window), FALSE);
        }
        break;
    case ControlOp::kSetParent:
        if (primary_view(context, "parent") != nullptr) attach_to_parent(*context.primary, control.parent);
        break;
    case ControlOp::kStopLoading:
        if (WebKitWebView* view = primary_view(context, "stop")) webkit_web_view_stop_loading(view);
        break;
    }
    wipe(control.text);
    wipe(control.cookie.value);
}

gboolean on_signal(gpointer data) {
    auto* pair = static_cast<std::pair<Context*, const char*>*>(data);
    pair->first->terminate(pair->second);
    return G_SOURCE_CONTINUE;
}

void on_activate(GtkApplication*, gpointer data) {
    auto& context = *static_cast<Context*>(data);
    if (context.primary != nullptr) return;
    GdkDisplay* display = gdk_display_get_default();
    const bool wayland = display != nullptr && std::strstr(G_OBJECT_TYPE_NAME(display), "Wayland") != nullptr;
    const char* disable = std::getenv("GDK_DISABLE");
    std::fprintf(stderr, "[webview] display=%s compositing=%s gdk_disable=%s\n", wayland ? "wayland" : "other",
                 context.environment.software_compositing ? "software" : "default",
                 log_token(disable != nullptr ? disable : "").c_str());
    if (!create_session(context) || (context.primary = create_surface(context, nullptr, nullptr)) == nullptr) {
        context.startup_failed = true;
        g_application_quit(G_APPLICATION(context.application));
        return;
    }
    run_cookie_actions(context, context.cookies.start(context.start));
    wipe(context.start.sign_in_value);
    wipe(context.start.url);
    if (!context.start.hidden) gtk_window_present(context.primary->window);
    if (!context.link.queue({.kind = EventKind::kReady})) {
        context.startup_failed = true;
        context.terminate("could not publish helper readiness");
    }
}

int run(int argc, char** argv) {
    if (argc != 1) {
        std::fputs("nightcap_webview_helper accepts its request only on stdin\n", stderr);
        return EXIT_FAILURE;
    }
    if (!drop_inherited_capabilities())
        std::fprintf(stderr, "[webview] could not drop inherited capabilities: %s\n", std::strerror(errno));
    std::optional<std::string> bytes = read_request();
    if (!bytes) {
        std::fputs("invalid webview request: cannot read bounded stdin request\n", stderr);
        return EXIT_FAILURE;
    }
    Result<Start> start = decode_start(*bytes);
    wipe(*bytes);
    if (!start) {
        std::fprintf(stderr, "invalid webview request: %s\n", start.error().message.c_str());
        return EXIT_FAILURE;
    }
    if (!replace_stdin() || !prepare_channel()) {
        std::fputs("invalid webview control channel\n", stderr);
        return EXIT_FAILURE;
    }
    Context context;
    context.start = std::move(*start);
    context.host_decides = context.start.host_decides_navigation;
    context.environment = decide_host_environment(kernel_version(), process_environment());
    if (!apply_environment(context.environment)) return EXIT_FAILURE;
    context.application = gtk_application_new(context.environment.app_id.c_str(), G_APPLICATION_NON_UNIQUE);
    std::pair<Context*, const char*> term{&context, "SIGTERM received"};
    std::pair<Context*, const char*> interrupt{&context, "SIGINT received"};
    const guint term_source = g_unix_signal_add(SIGTERM, on_signal, &term);
    const guint interrupt_source = g_unix_signal_add(SIGINT, on_signal, &interrupt);
    const bool linked = context.link.open(
        kChannelFd, [&context](Control control) { dispatch(context, std::move(control)); },
        [&context](const char* reason) { context.terminate(reason); });
    int status = EXIT_FAILURE;
    if (linked) {
        g_signal_connect(context.application, "activate", G_CALLBACK(on_activate), &context);
        status = g_application_run(G_APPLICATION(context.application), argc, argv);
    }
    cancel_held_navigations(context);
    context.link.flush_before_exit(std::chrono::seconds(1));
    g_source_remove(term_source);
    g_source_remove(interrupt_source);
    for (const auto& surface : context.surfaces) cancel_retry(*surface);
    g_object_unref(context.application);
    context.application = nullptr;
    if (context.session != nullptr) g_object_unref(context.session);
    ::close(kChannelFd);
    wipe(context.start.sign_in_value);
    return context.startup_failed || !linked ? EXIT_FAILURE : status;
}

}

}

int main(int argc, char** argv) { return nightcap::webview::run(argc, argv); }
