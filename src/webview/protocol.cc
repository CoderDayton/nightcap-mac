// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/webview/protocol.h"

#include <algorithm>
#include <cctype>

namespace nightcap::webview {
namespace {

constexpr std::string_view kControlMagic = "MWVC";
constexpr std::string_view kEventMagic = "MWVE";
constexpr std::string_view kStageCodes = "cfxp";
constexpr std::string_view kTypeCodes = "lfbrso";
constexpr std::string_view kReasonCodes = "cmau";
constexpr std::string_view kSignInCodes = "src";
constexpr std::string_view kHexDigits = "0123456789abcdef";

bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool is_token_char(char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte >= 0x21 && byte <= 0x7E && std::string_view("()<>@,;:\\\"/[]?={}").find(c) == std::string_view::npos;
}

bool has_control_bytes(std::string_view text) {
    return std::any_of(text.begin(), text.end(), [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte < 0x20 || byte == 0x7F;
    });
}

bool is_bit(std::string_view text) { return text == "0" || text == "1"; }

std::optional<std::uint64_t> parse_decimal(std::string_view text, std::size_t max_digits) {
    if (text.empty() || text.size() > max_digits || (text.size() > 1 && text.front() == '0')) return std::nullopt;
    std::uint64_t value = 0;
    for (char c : text) {
        if (!is_digit(c)) return std::nullopt;
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
    }
    return value;
}

std::optional<std::uint32_t> parse_id(std::string_view text) {
    const auto value = parse_decimal(text, 10);
    if (!value || *value == 0 || *value > 0xFFFFFFFFull) return std::nullopt;
    return static_cast<std::uint32_t>(*value);
}

std::optional<std::int64_t> parse_age(std::string_view text) {
    const bool negative = text.starts_with('-');
    const auto magnitude = parse_decimal(negative ? text.substr(1) : text, 9);
    if (!magnitude || (negative && *magnitude != 1)) return std::nullopt;
    const std::int64_t value = negative ? -1 : static_cast<std::int64_t>(*magnitude);
    if (value > kMaxCookieAgeSeconds) return std::nullopt;
    return value;
}

bool is_state_url(std::string_view url) { return url.size() <= kMaxUrlBytes && !has_control_bytes(url); }

bool cookie_is_valid(const Cookie& cookie) {
    if (cookie.name.empty() || cookie.name.size() > kMaxCookieNameBytes ||
        !std::all_of(cookie.name.begin(), cookie.name.end(), is_token_char)) {
        return false;
    }
    std::string lowered = cookie.name;
    for (char& c : lowered) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    if (lowered == ".roblosecurity") return false;
    if (cookie.value.size() > kMaxCookieValueBytes || !is_cookie_octets(cookie.value)) return false;
    if (cookie.domain.size() > kMaxCookieDomainBytes) return false;
    const std::string_view host = std::string_view(cookie.domain).substr(cookie.domain.starts_with('.') ? 1 : 0);
    if (!std::all_of(host.begin(), host.end(),
                     [](char c) { return (c >= 'a' && c <= 'z') || is_digit(c) || c == '-' || c == '.'; }) ||
        !is_roblox_host(host)) {
        return false;
    }
    if (!cookie.path.starts_with('/') || cookie.path.size() > kMaxCookiePathBytes || has_control_bytes(cookie.path) ||
        cookie.path.find(';') != std::string::npos) {
        return false;
    }
    return cookie.max_age >= -1 && cookie.max_age <= kMaxCookieAgeSeconds;
}

std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    for (;;) {
        const std::size_t at = text.find(separator);
        parts.push_back(text.substr(0, at));
        if (at == std::string_view::npos) return parts;
        text.remove_prefix(at + 1);
    }
}

std::string record(std::string_view magic, std::uint8_t code, std::string_view payload) {
    std::string out(magic);
    const auto size = static_cast<std::uint32_t>(payload.size());
    out.push_back(static_cast<char>(kProtocolVersion));
    out.push_back(static_cast<char>(code));
    out.append(2, '\0');
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<char>((size >> shift) & 0xFF));
    out.append(payload);
    return out;
}

struct Record {
    std::uint8_t code;
    std::string_view payload;
};

Result<Record> open_record(std::string_view magic, std::string_view bytes, std::string_view what) {
    if (bytes.size() < kHeaderBytes || !bytes.starts_with(magic) ||
        static_cast<std::uint8_t>(bytes[4]) != kProtocolVersion || bytes[6] != '\0' || bytes[7] != '\0') {
        return fail("webview " + std::string(what) + " record has an invalid header");
    }
    std::uint32_t size = 0;
    for (std::size_t i = 8; i < kHeaderBytes; ++i) size = (size << 8) | static_cast<std::uint8_t>(bytes[i]);
    if (size != bytes.size() - kHeaderBytes || size > kMaxPayloadBytes) {
        return fail("webview " + std::string(what) + " record has an invalid payload length");
    }
    return Record{static_cast<std::uint8_t>(bytes[5]), bytes.substr(kHeaderBytes)};
}

}

bool is_cookie_octets(std::string_view value) {
    return std::all_of(value.begin(), value.end(), [](char c) {
        const auto b = static_cast<unsigned char>(c);
        return b == 0x21 || (b >= 0x23 && b <= 0x2B) || (b >= 0x2D && b <= 0x3A) || (b >= 0x3C && b <= 0x5B) ||
               (b >= 0x5D && b <= 0x7E);
    });
}

bool is_sign_in_value(std::string_view value) {
    return !value.empty() && value.size() <= kMaxCookieValueBytes && is_cookie_octets(value);
}

std::optional<std::string> encode_cookie(const Cookie& cookie) {
    Cookie canonical = cookie;
    for (char& c : canonical.domain) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    if (!cookie_is_valid(canonical)) return std::nullopt;
    return canonical.name + '\t' + canonical.value + '\t' + canonical.domain + '\t' + canonical.path + '\t' +
           (canonical.secure ? '1' : '0') + '\t' + std::to_string(canonical.max_age);
}

std::optional<Cookie> decode_cookie(std::string_view payload) {
    const std::vector<std::string_view> fields = split(payload, '\t');
    if (fields.size() != 6 || !is_bit(fields[4])) return std::nullopt;
    const auto age = parse_age(fields[5]);
    if (!age) return std::nullopt;
    Cookie cookie{std::string(fields[0]), std::string(fields[1]), std::string(fields[2]),
                  std::string(fields[3]), fields[4] == "1",       *age};
    if (!cookie_is_valid(cookie)) return std::nullopt;
    return cookie;
}

std::optional<std::string> encode_navigation_state(const NavigationState& state) {
    const auto stage = static_cast<std::size_t>(state.stage);
    if (stage >= kStageCodes.size() || !is_state_url(state.url)) return std::nullopt;
    return std::string{kStageCodes[stage], state.can_go_back ? '1' : '0', state.can_go_forward ? '1' : '0'} + state.url;
}

std::optional<NavigationState> decode_navigation_state(std::string_view payload) {
    if (payload.size() < 3) return std::nullopt;
    const std::size_t stage = kStageCodes.find(payload[0]);
    if (stage == std::string_view::npos || !is_bit(payload.substr(1, 1)) || !is_bit(payload.substr(2, 1)))
        return std::nullopt;
    const std::string_view url = payload.substr(3);
    if (!is_state_url(url)) return std::nullopt;
    return NavigationState{static_cast<NavigationStage>(stage), payload[1] == '1', payload[2] == '1', std::string(url)};
}

std::optional<std::string> encode_navigation_request(const NavigationRequest& request) {
    const auto type = static_cast<std::size_t>(request.type);
    if (type >= kTypeCodes.size() || request.id == 0 || request.button > 9 || request.modifiers > 15 ||
        request.url.empty() || !is_state_url(request.url)) {
        return std::nullopt;
    }
    std::string out{
        kTypeCodes[type],
        request.new_window ? '1' : '0',
        ':',
        static_cast<char>('0' + request.button),
        ':',
        kHexDigits[request.modifiers],
        ':'};
    return out + std::to_string(request.id) + ':' + request.url;
}

std::optional<NavigationRequest> decode_navigation_request(std::string_view payload) {
    if (payload.size() < 8 || payload[2] != ':' || payload[4] != ':' || payload[6] != ':') return std::nullopt;
    const std::size_t type = kTypeCodes.find(payload[0]);
    const std::size_t modifiers = kHexDigits.find(payload[5]);
    if (type == std::string_view::npos || !is_bit(payload.substr(1, 1)) || !is_digit(payload[3]) ||
        modifiers == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view rest = payload.substr(7);
    const std::size_t colon = rest.find(':');
    if (colon == std::string_view::npos) return std::nullopt;
    const auto id = parse_id(rest.substr(0, colon));
    const std::string_view url = rest.substr(colon + 1);
    if (!id || url.empty() || !is_state_url(url)) return std::nullopt;
    return NavigationRequest{
        static_cast<NavigationType>(type),
        payload[1] == '1',
        static_cast<std::uint8_t>(payload[3] - '0'),
        static_cast<std::uint8_t>(modifiers),
        *id,
        std::string(url)};
}

std::optional<std::string> encode_decision(const Decision& decision) {
    if (decision.id == 0) return std::nullopt;
    return std::to_string(decision.id) + (decision.allow ? ":1" : ":0");
}

std::optional<Decision> decode_decision(std::string_view payload) {
    const std::size_t colon = payload.find(':');
    if (colon == std::string_view::npos || !is_bit(payload.substr(colon + 1))) return std::nullopt;
    const auto id = parse_id(payload.substr(0, colon));
    if (!id) return std::nullopt;
    return Decision{*id, payload[colon + 1] == '1'};
}

namespace {
bool is_parent_handle(std::string_view handle) {
    return !handle.empty() && handle.size() <= kMaxParentHandleBytes &&
           std::ranges::all_of(handle, [](char c) { return c > 0x20 && c < 0x7f; });
}
bool is_parent_side(int side) { return side > 0 && side <= kMaxParentSide; }
}

std::optional<std::string> encode_parent(const ParentWindow& parent) {
    if (!is_parent_side(parent.width) || !is_parent_side(parent.height) || !is_parent_handle(parent.handle))
        return std::nullopt;
    return std::to_string(parent.width) + 'x' + std::to_string(parent.height) + ' ' + parent.handle;
}

std::optional<ParentWindow> decode_parent(std::string_view payload) {
    const std::size_t cross = payload.find('x');
    const std::size_t space = payload.find(' ');
    if (cross == std::string_view::npos || space == std::string_view::npos || space < cross) return std::nullopt;
    const auto width = parse_id(payload.substr(0, cross));
    const auto height = parse_id(payload.substr(cross + 1, space - cross - 1));
    if (!width || !height || *width > kMaxParentSide || *height > kMaxParentSide) return std::nullopt;
    ParentWindow parent{static_cast<int>(*width), static_cast<int>(*height), std::string(payload.substr(space + 1))};
    if (!is_parent_handle(parent.handle)) return std::nullopt;
    return parent;
}

bool is_application_name(std::string_view name) {
    return name.size() <= kMaxApplicationNameBytes &&
           std::ranges::all_of(name, [](char c) { return c >= 0x20 && c < 0x7f; });
}

std::string user_agent_name(std::string_view name) {
    const auto token_char = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 ||
               std::string_view("!#$%&'*+-.^_`|~").find(c) != std::string_view::npos;
    };
    const auto blank = [](char c) { return c == ' ' || c == '\t'; };
    std::string out;
    std::size_t i = 0;
    while (i < name.size()) {
        if (blank(name[i])) {
            ++i;
            continue;
        }
        if (!out.empty()) out += ' ';
        if (name[i] == '(') {
            // A comment: balanced brackets, no escapes or control characters.
            int depth = 0;
            for (; i < name.size(); ++i) {
                const char c = name[i];
                const auto byte = static_cast<unsigned char>(c);
                depth += c == '(' ? 1 : c == ')' ? -1 : 0;
                out += (c == '\\' || byte < 0x20 || byte == 0x7f) ? '_' : c;
                if (depth == 0) {
                    ++i;
                    break;
                }
            }
            out.append(static_cast<std::size_t>(depth > 0 ? depth : 0), ')');
            continue;
        }
        // A product: a token, then at most one "/" followed by another token.
        const std::size_t start = out.size();
        bool slash = false;
        for (; i < name.size() && !blank(name[i]) && name[i] != '('; ++i) {
            const char c = name[i];
            const bool versioned = c == '/' && !slash && out.size() > start && i + 1 < name.size() &&
                                   !blank(name[i + 1]) && name[i + 1] != '(';
            slash = slash || versioned;
            out += token_char(c) || versioned ? c : '_';
        }
    }
    return out;
}

std::optional<std::string> encode_start(const Start& start) {
    const auto kind = static_cast<std::size_t>(start.sign_in);
    if (!validate_host_url(start.url) || kind >= kSignInCodes.size() || start.page_cookies.size() > kMaxPageCookies ||
        !is_application_name(start.application_name)) {
        return std::nullopt;
    }
    if (start.sign_in == SignIn::kSet ? !is_sign_in_value(start.sign_in_value) : !start.sign_in_value.empty()) {
        return std::nullopt;
    }
    std::string out(kStartMagic);
    const auto field = [&](std::string_view bytes) {
        out += std::to_string(bytes.size());
        out += '\n';
        out += bytes;
    };
    field(start.url);
    field(kSignInCodes.substr(kind, 1));
    field(start.sign_in_value);
    field(start.host_decides_navigation ? "1" : "0");
    field(std::to_string(start.page_cookies.size()));
    for (const Cookie& cookie : start.page_cookies) {
        const auto encoded = encode_cookie(cookie);
        if (!encoded) return std::nullopt;
        field(*encoded);
    }
    field(start.application_name);
    for (const bool bit : {start.private_data, start.hidden, start.autoplay, start.ad_messages, start.panel})
        field(bit ? "1" : "0");
    if (out.size() > kMaxStartBytes) return std::nullopt;
    return out;
}

Result<Start> decode_start(std::string_view bytes) {
    if (bytes.size() > kMaxStartBytes || !bytes.starts_with(kStartMagic)) {
        return fail("webview start request has an invalid protocol header");
    }
    bytes.remove_prefix(kStartMagic.size());
    const auto next = [&]() -> std::optional<std::string_view> {
        const std::size_t newline = bytes.find('\n');
        if (newline == std::string_view::npos) return std::nullopt;
        const auto size = parse_decimal(bytes.substr(0, newline), 7);
        if (!size || *size > bytes.size() - newline - 1) return std::nullopt;
        const std::string_view value = bytes.substr(newline + 1, static_cast<std::size_t>(*size));
        bytes.remove_prefix(newline + 1 + static_cast<std::size_t>(*size));
        return value;
    };
    const auto url = next();
    const auto kind = next();
    const auto value = next();
    const auto policy = next();
    const auto count_text = next();
    if (!url || !kind || !value || !policy || !count_text) return fail("webview start request is truncated");
    NIGHTCAP_TRY_VOID(validate_host_url(*url));
    const std::size_t sign_in = kind->size() == 1 ? kSignInCodes.find((*kind)[0]) : std::string_view::npos;
    if (sign_in == std::string_view::npos) return fail("webview start request has an unknown sign-in mode");
    Start start{std::string(*url), static_cast<SignIn>(sign_in), std::string(*value), {}, *policy == "1"};
    if (start.sign_in == SignIn::kSet ? !is_sign_in_value(*value) : !value->empty()) {
        return fail("webview start request has an invalid sign-in value");
    }
    if (!is_bit(*policy)) return fail("webview start request has an invalid navigation policy");
    const auto count = parse_decimal(*count_text, 2);
    if (!count || *count > kMaxPageCookies) return fail("webview start request has too many page cookies");
    for (std::uint64_t i = 0; i < *count; ++i) {
        const auto field = next();
        std::optional<Cookie> cookie = field ? decode_cookie(*field) : std::nullopt;
        if (!cookie) return fail("webview start request has a malformed page cookie");
        start.page_cookies.push_back(std::move(*cookie));
    }
    const auto name = next();
    if (!name || !is_application_name(*name)) return fail("webview start request has an invalid application name");
    start.application_name = std::string(*name);
    for (bool* bit : {&start.private_data, &start.hidden, &start.autoplay, &start.ad_messages, &start.panel}) {
        const auto flag = next();
        if (!flag || !is_bit(*flag)) return fail("webview start request has an invalid page option");
        *bit = *flag == "1";
    }
    if (!bytes.empty()) return fail("webview start request has trailing bytes");
    return start;
}

namespace {

bool no_nul(std::string_view text) { return text.find('\0') == std::string_view::npos; }

std::optional<std::string> control_payload(const Control& control) {
    switch (control.op) {
    case ControlOp::kLoadUrl:
        if (!validate_host_url(control.text)) return std::nullopt;
        return control.text;
    case ControlOp::kEvaluateJavaScript:
        if (control.text.size() > kMaxScriptBytes || !no_nul(control.text)) return std::nullopt;
        return control.text;
    case ControlOp::kSignInSet:
        if (!is_sign_in_value(control.text)) return std::nullopt;
        return control.text;
    case ControlOp::kClose:
    case ControlOp::kSignInRetain:
    case ControlOp::kSignInClear:
    case ControlOp::kGoBack:
    case ControlOp::kGoForward:
    case ControlOp::kStopLoading: return std::string();
    case ControlOp::kSetCookie:
    case ControlOp::kDeleteCookie: return encode_cookie(control.cookie);
    case ControlOp::kDecideNavigation: return encode_decision(control.decision);
    case ControlOp::kSetNavigationPolicy:
    case ControlOp::kShowWindow: return std::string(control.flag ? "1" : "0");
    case ControlOp::kSetParent: return encode_parent(control.parent);
    }
    return std::nullopt;
}

std::optional<std::string> event_payload(const Event& event) {
    switch (event.kind) {
    case EventKind::kReady:
    case EventKind::kSignedOut: return std::string();
    case EventKind::kHybridCommand:
    case EventKind::kAdMessage:
        if (event.text.empty() || event.text.size() > kMaxHybridBytes || !no_nul(event.text)) return std::nullopt;
        return event.text;
    case EventKind::kSignIn:
        if (!is_sign_in_value(event.text)) return std::nullopt;
        return event.text;
    case EventKind::kLaunchLink:
        if (!is_launch_link(event.text)) return std::nullopt;
        return event.text;
    case EventKind::kNavigationState: return encode_navigation_state(event.state);
    case EventKind::kNavigationRequest: return encode_navigation_request(event.request);
    case EventKind::kWebProcessTerminated: {
        const auto reason = static_cast<std::size_t>(event.reason);
        if (reason >= kReasonCodes.size()) return std::nullopt;
        return std::string(kReasonCodes.substr(reason, 1));
    }
    }
    return std::nullopt;
}

}

std::optional<std::string> encode_control(const Control& control) {
    const auto payload = control_payload(control);
    if (!payload || payload->size() > kMaxPayloadBytes) return std::nullopt;
    return record(kControlMagic, static_cast<std::uint8_t>(control.op), *payload);
}

Result<Control> decode_control(std::string_view bytes) {
    NIGHTCAP_TRY(opened, open_record(kControlMagic, bytes, "control"));
    if (opened.code < static_cast<std::uint8_t>(ControlOp::kLoadUrl) ||
        opened.code > static_cast<std::uint8_t>(ControlOp::kSetParent)) {
        return fail("webview control operation is unsupported");
    }
    Control control{.op = static_cast<ControlOp>(opened.code)};
    const std::string_view payload = opened.payload;
    switch (control.op) {
    case ControlOp::kLoadUrl:
    case ControlOp::kEvaluateJavaScript:
    case ControlOp::kSignInSet: control.text = std::string(payload); break;
    case ControlOp::kSetCookie:
    case ControlOp::kDeleteCookie: {
        auto cookie = decode_cookie(payload);
        if (!cookie) return fail("webview cookie is malformed or not for roblox.com");
        control.cookie = std::move(*cookie);
        break;
    }
    case ControlOp::kDecideNavigation: {
        const auto decision = decode_decision(payload);
        if (!decision) return fail("webview navigation decision is malformed");
        control.decision = *decision;
        break;
    }
    case ControlOp::kSetNavigationPolicy:
    case ControlOp::kShowWindow: control.flag = payload == "1"; break;
    case ControlOp::kSetParent: {
        auto parent = decode_parent(payload);
        if (!parent) return fail("webview parent window is malformed");
        control.parent = std::move(*parent);
        break;
    }
    default: break;
    }
    const auto canonical = control_payload(control);
    if (!canonical || *canonical != payload) return fail("webview control payload does not match its operation");
    return control;
}

std::optional<std::string> encode_event(const Event& event) {
    const auto payload = event_payload(event);
    if (!payload || payload->size() > kMaxPayloadBytes) return std::nullopt;
    return record(kEventMagic, static_cast<std::uint8_t>(event.kind), *payload);
}

Result<Event> decode_event(std::string_view bytes) {
    NIGHTCAP_TRY(opened, open_record(kEventMagic, bytes, "event"));
    if (opened.code < static_cast<std::uint8_t>(EventKind::kReady) ||
        opened.code > static_cast<std::uint8_t>(EventKind::kAdMessage)) {
        return fail("webview event type is unsupported");
    }
    Event event{.kind = static_cast<EventKind>(opened.code)};
    const std::string_view payload = opened.payload;
    switch (event.kind) {
    case EventKind::kHybridCommand:
    case EventKind::kAdMessage:
    case EventKind::kSignIn:
    case EventKind::kLaunchLink: event.text = std::string(payload); break;
    case EventKind::kNavigationState: {
        auto state = decode_navigation_state(payload);
        if (!state) return fail("webview navigation state is malformed");
        event.state = std::move(*state);
        break;
    }
    case EventKind::kNavigationRequest: {
        auto request = decode_navigation_request(payload);
        if (!request) return fail("webview navigation request is malformed");
        event.request = std::move(*request);
        break;
    }
    case EventKind::kWebProcessTerminated: {
        const std::size_t reason = payload.size() == 1 ? kReasonCodes.find(payload[0]) : std::string_view::npos;
        if (reason == std::string_view::npos) return fail("webview process termination reason is unknown");
        event.reason = static_cast<TerminationReason>(reason);
        break;
    }
    default: break;
    }
    const auto canonical = event_payload(event);
    if (!canonical || *canonical != payload) return fail("webview event payload does not match its type");
    return event;
}

}
