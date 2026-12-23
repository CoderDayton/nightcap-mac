// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/webview/roblox_url.h"

namespace nightcap::webview {

inline constexpr std::uint8_t kProtocolVersion = 4;
inline constexpr int kChannelFd = 198;
inline constexpr std::size_t kHeaderBytes = 12;
inline constexpr std::size_t kMaxPayloadBytes = 65536;
inline constexpr std::size_t kMaxRecordBytes = kHeaderBytes + kMaxPayloadBytes;
inline constexpr std::size_t kMaxCookieValueBytes = 16384;
inline constexpr std::size_t kMaxCookieNameBytes = 256;
inline constexpr std::size_t kMaxCookieDomainBytes = 255;
inline constexpr std::size_t kMaxCookiePathBytes = 1024;
inline constexpr std::int64_t kMaxCookieAgeSeconds = 34560000;
inline constexpr std::size_t kMaxScriptBytes = 65536;
inline constexpr std::size_t kMaxHybridBytes = 65536;
inline constexpr std::size_t kMaxPageCookies = 16;
inline constexpr std::size_t kMaxApplicationNameBytes = 512;
inline constexpr std::size_t kMaxCookieBytes =
    kMaxCookieNameBytes + kMaxCookieValueBytes + kMaxCookieDomainBytes + kMaxCookiePathBytes + 1 + 9 + 5;
inline constexpr std::string_view kStartMagic = "NIGHTCAP-WEBVIEW 6\n";
inline constexpr std::size_t kMaxStartBytes = kStartMagic.size() + 10 * 8 + kMaxUrlBytes + kMaxCookieValueBytes +
                                              kMaxPageCookies * (kMaxCookieBytes + 8) + kMaxApplicationNameBytes;

enum class NavigationStage : std::uint8_t { kCommitted, kFinished, kFailed, kFailedProvisional };
enum class NavigationType : std::uint8_t {
    kLinkClicked,
    kFormSubmitted,
    kBackForward,
    kReload,
    kFormResubmitted,
    kOther
};
enum Modifier : std::uint8_t { kShift = 1, kControl = 2, kAlt = 4, kSuper = 8 };
enum class TerminationReason : std::uint8_t { kCrashed, kMemoryLimit, kApi, kUnknown };

struct Cookie {
    std::string name{}, value{}, domain{}, path{};
    bool secure = false;
    std::int64_t max_age = -1;
    friend bool operator==(const Cookie&, const Cookie&) = default;
};

enum class SignIn : std::uint8_t { kSet, kRetain, kClear };

struct Start {
    std::string url{};
    SignIn sign_in = SignIn::kRetain;
    std::string sign_in_value{};
    std::vector<Cookie> page_cookies{};
    bool host_decides_navigation = false;
    // Appended to the engine's user agent, as WKWebView does with applicationNameForUserAgent.
    std::string application_name{};
    // WKWebsiteDataStore.nonPersistentDataStore: nothing is read from or kept in the saved profile.
    bool private_data = false;
    // The page's window is not on screen yet; it appears on ControlOp::kShowWindow.
    bool hidden = false;
    // mediaTypesRequiringUserActionForPlayback is none: media plays without a click.
    bool autoplay = false;
    // The client registered RobloxAdPlayer, whose messages are strings.
    bool ad_messages = false;
    // The page is drawn inside one of the app's windows, so its own has no frame.
    bool panel = false;
    friend bool operator==(const Start&, const Start&) = default;
};

struct NavigationState {
    NavigationStage stage = NavigationStage::kCommitted;
    bool can_go_back = false, can_go_forward = false;
    std::string url{};
    friend bool operator==(const NavigationState&, const NavigationState&) = default;
};

struct NavigationRequest {
    NavigationType type = NavigationType::kOther;
    bool new_window = false;
    std::uint8_t button = 0, modifiers = 0;
    std::uint32_t id = 0;
    std::string url{};
    friend bool operator==(const NavigationRequest&, const NavigationRequest&) = default;
};

struct Decision {
    std::uint32_t id = 0;
    bool allow = false;
    friend bool operator==(const Decision&, const Decision&) = default;
};

// The game window a page's window sits on as its child: its size, and its Wayland xdg-foreign handle.
inline constexpr std::size_t kMaxParentHandleBytes = 256;
inline constexpr int kMaxParentSide = 16384;
struct ParentWindow {
    int width = 0, height = 0;
    std::string handle{};
    friend bool operator==(const ParentWindow&, const ParentWindow&) = default;
};

enum class ControlOp : std::uint8_t {
    kLoadUrl = 1,
    kEvaluateJavaScript,
    kClose,
    kSignInSet,
    kSignInRetain,
    kSignInClear,
    kGoBack,
    kGoForward,
    kSetCookie,
    kDeleteCookie,
    kDecideNavigation,
    kSetNavigationPolicy,
    kShowWindow,
    kStopLoading,
    kSetParent,
};

struct Control {
    ControlOp op = ControlOp::kClose;
    std::string text{};
    Cookie cookie{};
    Decision decision{};
    ParentWindow parent{};
    bool flag = false;
    friend bool operator==(const Control&, const Control&) = default;

    static Control of(ControlOp op) { return Control{.op = op}; }
    static Control load_url(std::string url) { return Control{.op = ControlOp::kLoadUrl, .text = std::move(url)}; }
    static Control evaluate(std::string script) {
        return Control{.op = ControlOp::kEvaluateJavaScript, .text = std::move(script)};
    }
    static Control sign_in_set(std::string value) {
        return Control{.op = ControlOp::kSignInSet, .text = std::move(value)};
    }
    static Control set_cookie(Cookie c) { return Control{.op = ControlOp::kSetCookie, .cookie = std::move(c)}; }
    static Control delete_cookie(Cookie c) { return Control{.op = ControlOp::kDeleteCookie, .cookie = std::move(c)}; }
    static Control decide(std::uint32_t id, bool allow) {
        return Control{.op = ControlOp::kDecideNavigation, .decision = {.id = id, .allow = allow}};
    }
    static Control navigation_policy(bool host_decides) {
        return Control{.op = ControlOp::kSetNavigationPolicy, .flag = host_decides};
    }
    static Control show_window(bool shown) { return Control{.op = ControlOp::kShowWindow, .flag = shown}; }
    static Control set_parent(ParentWindow parent) {
        return Control{.op = ControlOp::kSetParent, .parent = std::move(parent)};
    }
};

enum class EventKind : std::uint8_t {
    kReady = 1,
    kHybridCommand,
    kSignIn,
    kSignedOut,
    kNavigationState,
    kNavigationRequest,
    kWebProcessTerminated,
    kLaunchLink,
    kAdMessage,
};

struct Event {
    EventKind kind = EventKind::kReady;
    std::string text{};
    NavigationState state{};
    NavigationRequest request{};
    TerminationReason reason = TerminationReason::kUnknown;
    friend bool operator==(const Event&, const Event&) = default;
};

std::optional<std::string> encode_cookie(const Cookie& cookie);
std::optional<Cookie> decode_cookie(std::string_view payload);
std::optional<std::string> encode_navigation_state(const NavigationState& state);
std::optional<NavigationState> decode_navigation_state(std::string_view payload);
std::optional<std::string> encode_navigation_request(const NavigationRequest& request);
std::optional<NavigationRequest> decode_navigation_request(std::string_view payload);
std::optional<std::string> encode_decision(const Decision& decision);
std::optional<Decision> decode_decision(std::string_view payload);
std::optional<std::string> encode_parent(const ParentWindow& parent);
std::optional<ParentWindow> decode_parent(std::string_view payload);

bool is_cookie_octets(std::string_view value);
bool is_sign_in_value(std::string_view value);
bool is_application_name(std::string_view name);
// The client's applicationNameForUserAgent reshaped into the product and
// comment words WebKit accepts after its own user agent; empty for none.
std::string user_agent_name(std::string_view name);

std::optional<std::string> encode_start(const Start& start);
Result<Start> decode_start(std::string_view bytes);
std::optional<std::string> encode_control(const Control& control);
Result<Control> decode_control(std::string_view record);
std::optional<std::string> encode_event(const Event& event);
Result<Event> decode_event(std::string_view record);

}
