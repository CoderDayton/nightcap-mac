// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/bridge.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "cookie_sync.h"
#include "helper/surface.h"
#include "hybrid.h"

namespace nightcap::webview {
namespace {

constexpr char kBridgeWorld[] = "nightcap-bridge";
constexpr char kAdHandlerName[] = "RobloxAdPlayer";

// The page's window.webkit.messageHandlers; %s adds RobloxAdPlayer when the client registered it. It must stay
// extensible, as Studio adds a roblox handler; ours are read-only.
constexpr char kTopFrameRelay[] =
    "(()=>{const post=(m)=>{document.dispatchEvent(new CustomEvent('nightcap-hybrid',"
    "{detail:(m&&typeof m.command==='string')?m.command:null}));};"
    "const ad=(m)=>{document.dispatchEvent(new CustomEvent('nightcap-ad',{detail:typeof m==='string'?m:null}));};"
    "const handlers=Object.defineProperties({},Object.fromEntries(Object.entries({"
    "RobloxWKHybrid:Object.freeze({postMessage:post})%s}).map(([k,v])=>[k,{value:v,enumerable:true}])));"
    "Object.defineProperty(window,'webkit',{value:Object.freeze({messageHandlers:handlers}),"
    "configurable:false,writable:false});})();";
constexpr char kAdEntry[] = ",RobloxAdPlayer:Object.freeze({postMessage:ad})";

constexpr char kBridgeListener[] =
    "document.addEventListener('nightcap-hybrid',(e)=>{if(typeof e.detail==='string')"
    "window.webkit.messageHandlers.RobloxWKHybrid.postMessage({command:e.detail});});";
constexpr char kAdListener[] =
    "document.addEventListener('nightcap-ad',(e)=>{if(typeof e.detail==='string')"
    "window.webkit.messageHandlers.RobloxAdPlayer.postMessage(e.detail);});";

void add_top_frame_script(WebKitUserContentManager* content, const char* source, const char* world) {
    WebKitUserScript* script =
        world == nullptr
            ? webkit_user_script_new(source, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
                                     WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, nullptr, nullptr)
            : webkit_user_script_new_for_world(source, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
                                               WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, world, nullptr, nullptr);
    webkit_user_content_manager_add_script(content, script);
    webkit_user_script_unref(script);
}

std::optional<std::string> command_of(JSCValue* value) {
    if (value == nullptr || !jsc_value_is_object(value)) return std::nullopt;
    JSCValue* property = jsc_value_object_get_property(value, "command");
    std::optional<std::string> command;
    if (property != nullptr && jsc_value_is_string(property)) {
        gchar* text = jsc_value_to_string(property);
        if (text != nullptr) {
            command.emplace(text);
            std::memset(text, 0, command->size());
            g_free(text);
        }
    }
    if (property != nullptr) g_object_unref(property);
    if (command && !is_hybrid_command(*command)) {
        wipe(*command);
        command.reset();
    }
    return command;
}

void on_message(WebKitUserContentManager*, JSCValue* value, gpointer data) {
    auto* surface = static_cast<Surface*>(data);
    const char* uri = surface->view != nullptr ? webkit_web_view_get_uri(surface->view) : nullptr;
    if (uri == nullptr || classify_navigation(uri) != PageAccess::kPrivileged) {
        std::fputs("[webview] rejected RobloxWKHybrid from untrusted origin\n", stderr);
        return;
    }
    std::optional<std::string> command = command_of(value);
    if (!command) {
        std::fputs("[webview] rejected RobloxWKHybrid command envelope\n", stderr);
        return;
    }
    if (const auto event = parse_hybrid_event(*command)) {
        std::fprintf(stderr, "[webview] hybrid event feature=%s\n", std::string(feature_name(event->feature)).c_str());
    } else {
        std::fprintf(stderr, "[webview] hybrid command %s\n", describe_hybrid_command(*command).c_str());
    }
    surface->context->send({.kind = EventKind::kHybridCommand, .text = *command},
                           "[webview] could not forward RobloxWKHybrid command");
    wipe(*command);
}

// The ad page posts JSON strings; the client checks the page's origin and parses them.
void on_ad_message(WebKitUserContentManager*, JSCValue* value, gpointer data) {
    auto* surface = static_cast<Surface*>(data);
    const char* uri = surface->view != nullptr ? webkit_web_view_get_uri(surface->view) : nullptr;
    if (uri == nullptr || classify_navigation(uri) != PageAccess::kPrivileged) {
        std::fputs("[webview] rejected RobloxAdPlayer from untrusted origin\n", stderr);
        return;
    }
    if (value == nullptr || !jsc_value_is_string(value)) return;
    gchar* text = jsc_value_to_string(value);
    if (text == nullptr) return;
    std::string body(text);
    g_free(text);
    if (!surface->context->send({.kind = EventKind::kAdMessage, .text = std::move(body)},
                                "[webview] could not forward RobloxAdPlayer message")) {
        std::fputs("[webview] RobloxAdPlayer message was empty or too large\n", stderr);
    }
}

bool register_handler(Surface& surface, WebKitUserContentManager* content, const char* name, GCallback callback) {
    const std::string signal = std::string("script-message-received::") + name;
    g_signal_connect(content, signal.c_str(), callback, &surface);
    return webkit_user_content_manager_register_script_message_handler(content, name, kBridgeWorld) != FALSE;
}

}

bool connect_bridge(Surface& surface, WebKitUserContentManager* content) {
    const bool ads = surface.context->start.ad_messages;
    if (!register_handler(surface, content, std::string(kHybridHandlerName).c_str(), G_CALLBACK(on_message)) ||
        (ads && !register_handler(surface, content, kAdHandlerName, G_CALLBACK(on_ad_message)))) {
        return false;
    }
    gchar* relay = g_strdup_printf(kTopFrameRelay, ads ? kAdEntry : "");
    add_top_frame_script(content, relay, nullptr);
    g_free(relay);
    add_top_frame_script(content, kBridgeListener, kBridgeWorld);
    if (ads) add_top_frame_script(content, kAdListener, kBridgeWorld);
    return true;
}

}
