// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/webview/protocol.h"

#include <gtest/gtest.h>

#include <array>
#include <cctype>
#include <random>
#include <string>
#include <string_view>

namespace nightcap::webview {
namespace {

using namespace std::string_literals;

// WebKit's isValidUserAgentHeaderValue: product *( SP+ ( product / comment ) ),
// product = token ["/" token].
bool token_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 ||
           std::string_view("!#$%&'*+-.^_`|~").find(c) != std::string_view::npos;
}
bool skip_token(std::string_view s, std::size_t& i) {
    const std::size_t start = i;
    while (i < s.size() && token_char(s[i])) ++i;
    return i > start;
}
bool skip_product(std::string_view s, std::size_t& i) {
    if (!skip_token(s, i)) return false;
    if (i < s.size() && s[i] == '/') return skip_token(s, ++i);
    return true;
}
bool skip_comment(std::string_view s, std::size_t& i) {
    if (i >= s.size() || s[i] != '(') return false;
    ++i;
    while (i < s.size() && s[i] != ')') {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c == '(') {
            if (!skip_comment(s, i)) return false;
        } else if (c == '\\' || (c < 0x20 && c != '\t') || c == 0x7f) {
            return false;
        } else {
            ++i;
        }
    }
    return i < s.size() && s[i++] == ')';
}
bool valid_user_agent(std::string_view s) {
    std::size_t i = 0;
    if (!skip_product(s, i)) return false;
    while (i < s.size()) {
        const std::size_t spaces = i;
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        if (i == spaces || i == s.size()) return false;
        if (s[i] == '(' ? !skip_comment(s, i) : !skip_product(s, i)) return false;
    }
    return true;
}

TEST(ProtocolTest, UserAgentNamesFollowWebKitsGrammar) {
    const std::string engine =
        "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Safari/605.1.15";
    EXPECT_EQ(user_agent_name("Roblox/Darwin RobloxApp/0.748.0.7481526 (GlobalDist; RobloxDirectDownload)"),
              "Roblox/Darwin RobloxApp/0.748.0.7481526 (GlobalDist; RobloxDirectDownload)");
    EXPECT_EQ(user_agent_name("Roblox/Darwin  RobloxApp/1 "), "Roblox/Darwin RobloxApp/1");
    EXPECT_EQ(user_agent_name("Roblox/Darwin Device:MacBookPro16,1"), "Roblox/Darwin Device_MacBookPro16_1");
    EXPECT_EQ(user_agent_name("a/b/c (x"), "a/b_c (x)");
    EXPECT_EQ(user_agent_name(""), "");
    for (const std::string name :
         {"Roblox/Darwin", "Roblox/Darwin  RobloxApp/1 ", "Roblox/Darwin Device:MacBookPro16,1", "a/b/c (x",
          "/lead trail/ (a\\b) (nested (ok)) x)y", "(only comment)", ") ( ((", "k=v;w"}) {
        const std::string cleaned = user_agent_name(name);
        EXPECT_TRUE(cleaned.empty() || valid_user_agent(engine + " " + cleaned)) << name << " -> " << cleaned;
    }
}

Cookie theme(std::string domain = ".roblox.com") {
    return {"RBXThemeOverride", "dark", std::move(domain), "/", false, -1};
}

TEST(ProtocolTest, CookiesKeepTheirPinnedEncoding) {
    EXPECT_EQ(encode_cookie(theme(".Roblox.com")).value(), "RBXThemeOverride\tdark\t.roblox.com\t/\t0\t-1");
    EXPECT_EQ(decode_cookie("RBXThemeOverride\tdark\t.roblox.com\t/\t0\t-1").value(), theme());
    EXPECT_EQ(decode_cookie("RBXHideThemeSetting\t\twww.roblox.com\t/my\t1\t34560000").value(),
              (Cookie{"RBXHideThemeSetting", "", "www.roblox.com", "/my", true, 34560000}));
    for (const Cookie& bad :
         {Cookie{".ROBLOSECURITY", "x", ".roblox.com", "/"}, Cookie{".RobloSecurity", "x", "roblox.com", "/"},
          Cookie{"", "x", "roblox.com", "/"}, Cookie{std::string(257, 'n'), "x", "roblox.com", "/"},
          Cookie{"a b", "x", "roblox.com", "/"}, Cookie{"a", "x;y", "roblox.com", "/"},
          Cookie{"a", "x\"", "roblox.com", "/"}, Cookie{"a", std::string(16385, 'v'), "roblox.com", "/"},
          Cookie{"a", "x", "evilroblox.com", "/"}, Cookie{"a", "x", "roblox.com.evil.org", "/"},
          Cookie{"a", "x", "..roblox.com", "/"}, Cookie{"a", "x", "roblox.com", "nopath"},
          Cookie{"a", "x", "roblox.com", "/a;b"}, Cookie{"a", "x", "roblox.com", "/a\tb"},
          Cookie{"a", "x", "roblox.com", "/" + std::string(1024, 'p')}, Cookie{"a", "x", "roblox.com", "/", false, -2},
          Cookie{"a", "x", "roblox.com", "/", false, 34560001}}) {
        EXPECT_FALSE(encode_cookie(bad)) << bad.name << " " << bad.domain << " " << bad.path;
    }
    for (const char* bad :
         {"a\tx\troblox.com\t/\t0\t-1\t", "a\tx\troblox.com\t/\t2\t-1", "a\tx\troblox.com\t/\t0\t01",
          "a\tx\troblox.com\t/\t0\t-0", "a\tx\troblox.com\t/\t0\t+1", "a\tx\tRoblox.com\t/\t0\t-1",
          "a\tx\troblox.com\t/\t0", "a\tx\troblox.com\t/\t0\t1x"}) {
        EXPECT_FALSE(decode_cookie(bad)) << bad;
    }
}

TEST(ProtocolTest, NavigationStatesRequestsAndDecisions) {
    EXPECT_EQ(encode_navigation_state({NavigationStage::kFinished, true, false, "https://www.roblox.com/"}).value(),
              "f10https://www.roblox.com/");
    EXPECT_EQ(decode_navigation_state("p00").value(),
              (NavigationState{NavigationStage::kFailedProvisional, false, false, ""}));
    for (const char* bad : {"f1", "q00", "f20", "f00a\nb", ""}) EXPECT_FALSE(decode_navigation_state(bad)) << bad;

    const NavigationRequest request{NavigationType::kLinkClicked, true, 2, kControl | kSuper, 7,
                                    "https://www.roblox.com/a:b"};
    EXPECT_EQ(encode_navigation_request(request).value(), "l1:2:a:7:https://www.roblox.com/a:b");
    EXPECT_EQ(decode_navigation_request("l1:2:a:7:https://www.roblox.com/a:b").value(), request);
    EXPECT_EQ(decode_navigation_request("o0:0:0:4294967295:x").value().id, 4294967295u);
    for (const char* bad :
         {"l1:2:a:0:https://x", "l1:2:a:07:https://x", "l1:2:a:4294967296:https://x", "z1:2:a:7:https://x",
          "l2:2:a:7:https://x", "l1:x:a:7:https://x", "l1:2:g:7:https://x", "l1:2:A:7:https://x",
          "l1:2:a:7:", "l1:2:a:7", "l1:2:a::https://x", "l1:2:a:7:https://x\n", "l12:a:7:https://x",
          "l1:2:a:12345678901:https://x"}) {
        EXPECT_FALSE(decode_navigation_request(bad)) << bad;
    }
    for (const NavigationRequest& bad :
         {NavigationRequest{.id = 0, .url = "u"}, NavigationRequest{.button = 10, .id = 1, .url = "u"},
          NavigationRequest{.modifiers = 16, .id = 1, .url = "u"}, NavigationRequest{.id = 1}}) {
        EXPECT_FALSE(encode_navigation_request(bad));
    }
    EXPECT_EQ(decode_decision("42:1").value(), (Decision{42, true}));
    for (const char* bad : {"", "42", "42:", "42:2", "0:1", "042:1", ":1", "42:1:", "4294967296:1"}) {
        EXPECT_FALSE(decode_decision(bad)) << bad;
    }
    EXPECT_FALSE(encode_decision({0, true}));
}

TEST(ProtocolTest, StartRequestCarriesTheFirstLoad) {
    const Start start{"https://www.roblox.com/login", SignIn::kSet, "TOKEN", {theme()}, true};
    const std::string bytes = encode_start(start).value();
    EXPECT_EQ(
        bytes,
        "NIGHTCAP-WEBVIEW "
        "6\n28\nhttps://www.roblox.com/login1\ns5\nTOKEN1\n11\n140\nRBXThemeOverride\tdark\t.roblox.com\t/\t0\t-10\n"
        "1\n01\n01\n01\n01\n0"s);
    EXPECT_EQ(decode_start(bytes).value(), start);
    EXPECT_FALSE(encode_start({"https://example.org/", SignIn::kRetain}));
    EXPECT_FALSE(encode_start({"https://www.roblox.com/", SignIn::kSet, ""}));
    EXPECT_FALSE(encode_start({"https://www.roblox.com/", SignIn::kClear, "x"}));
    EXPECT_FALSE(encode_start({"https://www.roblox.com/", SignIn::kRetain, "", std::vector<Cookie>(17, theme())}));
    EXPECT_TRUE(encode_start({"https://www.roblox.com/", SignIn::kRetain, "", std::vector<Cookie>(16, theme())}));
    const Start largest{
        "https://www.roblox.com/" + std::string(kMaxUrlBytes - 23, 'a'),
        SignIn::kSet,
        std::string(kMaxCookieValueBytes, 'v'),
        std::vector<Cookie>(kMaxPageCookies,
                            Cookie{
                                std::string(kMaxCookieNameBytes, 'n'), std::string(kMaxCookieValueBytes, 'v'),
                                "." + std::string(kMaxCookieDomainBytes - 12, 'd') + ".roblox.com",
                                "/" + std::string(kMaxCookiePathBytes - 1, 'p'), true, 34560000}),
        true,
        std::string(kMaxApplicationNameBytes, 'r'),
        true,
        true,
        true,
        true,
        true};
    const auto encoded = encode_start(largest);
    ASSERT_TRUE(encoded);
    EXPECT_LE(encoded->size(), kMaxStartBytes);
    EXPECT_EQ(decode_start(*encoded).value(), largest);
    EXPECT_FALSE(decode_start(bytes + "x"));
    EXPECT_FALSE(decode_start("NIGHTCAP-WEBVIEW 4\n28\nhttps://www.roblox.com/login"));
    std::string option = bytes;
    option.back() = '2';
    EXPECT_EQ(decode_start(option).error().message, "webview start request has an invalid page option");
    EXPECT_FALSE(decode_start(bytes.substr(0, bytes.size() - 1)));
    EXPECT_FALSE(decode_start(std::string(kMaxStartBytes + 1, 'x')));
}

// The client's applicationNameForUserAgent; the site only offers in-app joins when it sees it.
TEST(ProtocolTest, StartRequestCarriesTheClientsApplicationName) {
    Start start{"https://www.roblox.com/home", SignIn::kRetain};
    start.application_name = "Roblox/Darwin RobloxApp/0.748.0.7481526 (GlobalDist; RobloxDirectDownload)";
    EXPECT_EQ(decode_start(encode_start(start).value()).value(), start);
    for (const std::string& bad :
         {"two\nlines"s, "tab\there"s, std::string(kMaxApplicationNameBytes + 1, 'r'), "nul\0"s}) {
        start.application_name = bad;
        EXPECT_FALSE(encode_start(start)) << bad;
    }
}

TEST(ProtocolTest, ControlsRoundTripAndRejectBadPayloads) {
    for (const Control& control :
         {Control::load_url("https://www.roblox.com/home"), Control::evaluate("1+1"), Control::evaluate(""),
          Control::of(ControlOp::kClose), Control::sign_in_set("abc"), Control::of(ControlOp::kSignInRetain),
          Control::of(ControlOp::kSignInClear), Control::of(ControlOp::kGoBack), Control::of(ControlOp::kGoForward),
          Control::set_cookie(theme()), Control::delete_cookie(theme()), Control::decide(7, false),
          Control::navigation_policy(true), Control::show_window(true), Control::show_window(false),
          Control::of(ControlOp::kStopLoading), Control::set_parent({1920, 1080, "KfXq2:toplevel-7"})}) {
        const auto bytes = encode_control(control);
        ASSERT_TRUE(bytes) << static_cast<int>(control.op);
        EXPECT_EQ(decode_control(*bytes).value(), control);
    }
    EXPECT_FALSE(encode_control(Control::load_url("https://example.org/")));
    EXPECT_FALSE(encode_control(Control::evaluate("a\0b"s)));
    EXPECT_FALSE(encode_control(Control::evaluate(std::string(kMaxScriptBytes + 1, 'x'))));
    EXPECT_FALSE(encode_control(Control::sign_in_set("")));
    EXPECT_FALSE(encode_control(Control::sign_in_set("a;b")));
    EXPECT_FALSE(encode_control(Control::set_cookie(theme("example.org"))));
    EXPECT_FALSE(encode_control(Control::decide(0, true)));
    for (const ParentWindow& parent :
         {ParentWindow{0, 1080, "h"}, ParentWindow{1920, kMaxParentSide + 1, "h"}, ParentWindow{1920, 1080, ""},
          ParentWindow{1920, 1080, "a b"}, ParentWindow{1920, 1080, "a\x01"},
          ParentWindow{1920, 1080, std::string(kMaxParentHandleBytes + 1, 'h')}})
        EXPECT_FALSE(encode_control(Control::set_parent(parent))) << parent.handle;
    const std::string parent = encode_control(Control::set_parent({1920, 1080, "h"})).value();
    const auto carrying = [&parent](std::string_view payload) {
        std::string record = parent.substr(0, 12) + std::string(payload);
        for (std::size_t i = 0; i < 4; ++i) record[8 + i] = static_cast<char>((payload.size() >> (8 * (3 - i))) & 0xff);
        return record;
    };
    ASSERT_TRUE(decode_control(carrying("1920x1080 h")));
    for (const char* payload : {"01920x1080 h", "1920x1080h", "1920x1080 ", "1920 h", "1920x0 h", "1920x1080 a b"})
        EXPECT_EQ(decode_control(carrying(payload)).error().message, "webview parent window is malformed") << payload;
    std::string decide = encode_control(Control::decide(7, false)).value();
    decide.back() = '5';
    EXPECT_EQ(decode_control(decide).error().message, "webview navigation decision is malformed");
    std::string policy = encode_control(Control::navigation_policy(true)).value();
    policy.back() = '\x01';
    EXPECT_FALSE(decode_control(policy));
    std::string close = encode_control(Control::of(ControlOp::kClose)).value();
    EXPECT_FALSE(decode_control(close + "x")) << "a close carries nothing";
    close[5] = 99;
    EXPECT_EQ(decode_control(close).error().message, "webview control operation is unsupported");
    EXPECT_FALSE(decode_control("MWVC"));
    EXPECT_FALSE(decode_control(encode_event({.kind = EventKind::kReady}).value())) << "an event is not a control";
}

TEST(ProtocolTest, EventsRoundTripAndRejectBadPayloads) {
    for (const Event& event :
         {Event{.kind = EventKind::kReady}, Event{.kind = EventKind::kSignedOut},
          Event{.kind = EventKind::kHybridCommand, .text = R"({"moduleID":"Navigation"})"},
          Event{.kind = EventKind::kSignIn, .text = "TOKEN"},
          Event{
              .kind = EventKind::kNavigationState,
              .state = {NavigationStage::kCommitted, true, true, "https://www.roblox.com/"}},
          Event{
              .kind = EventKind::kNavigationRequest, .request = {NavigationType::kOther, false, 0, 0, 3, "https://x/"}},
          Event{.kind = EventKind::kWebProcessTerminated, .reason = TerminationReason::kMemoryLimit},
          Event{.kind = EventKind::kLaunchLink, .text = "roblox-player:1+launchmode:play+gameinfo:abc"},
          Event{.kind = EventKind::kAdMessage, .text = R"({"type":"adStarted"})"}}) {
        const auto bytes = encode_event(event);
        ASSERT_TRUE(bytes) << static_cast<int>(event.kind);
        EXPECT_EQ(decode_event(*bytes).value(), event);
    }
    EXPECT_FALSE(encode_event({.kind = EventKind::kHybridCommand}));
    EXPECT_FALSE(encode_event({.kind = EventKind::kHybridCommand, .text = std::string(kMaxHybridBytes + 1, 'x')}));
    EXPECT_TRUE(encode_event({.kind = EventKind::kHybridCommand, .text = std::string(kMaxHybridBytes, 'x')}));
    EXPECT_FALSE(encode_event({.kind = EventKind::kAdMessage}));
    EXPECT_FALSE(encode_event({.kind = EventKind::kAdMessage, .text = "a\0b"s}));
    EXPECT_FALSE(encode_event({.kind = EventKind::kAdMessage, .text = std::string(kMaxHybridBytes + 1, 'x')}));
    EXPECT_FALSE(encode_event({.kind = EventKind::kSignIn, .text = std::string(kMaxCookieValueBytes + 1, 'x')}));
    for (const char* bad : {"", "https://www.roblox.com/", "roblox-studio:1", "roblox-player:1\n"}) {
        EXPECT_FALSE(encode_event({.kind = EventKind::kLaunchLink, .text = bad})) << bad;
    }
    std::string launch = encode_event({.kind = EventKind::kLaunchLink, .text = "roblox:1"}).value();
    launch.replace(launch.size() - 8, 6, "https:");
    EXPECT_FALSE(decode_event(launch)) << "the helper cannot hand over a page as a launch link";
    std::string ready = encode_event({.kind = EventKind::kReady}).value();
    EXPECT_FALSE(decode_event(ready + "x"));
    ready[11] = 1;
    EXPECT_EQ(decode_event(ready).error().message, "webview event record has an invalid payload length");
}

class Corpus {
public:
    explicit Corpus(unsigned seed) : random_(seed) {}

    std::size_t below(std::size_t n) { return static_cast<std::size_t>(random_() % n); }
    std::string from(std::string_view alphabet, std::size_t min, std::size_t max) {
        std::string out;
        for (std::size_t n = min + below(max - min + 1); n > 0; --n) out += alphabet[below(alphabet.size())];
        return out;
    }
    std::string url() {
        return "https://" + std::string(below(2) ? "www." : "") + "roblox.com/" + from("abc/-_~", 0, 30) + "?" +
               from("abc%=&#?", 0, 20);
    }
    std::string page_url() { return from("abcxyz:/.?#&=%", 1, 60); }
    Cookie cookie() {
        static const std::string domains[] = {"roblox.com", ".roblox.com", "www.roblox.com", ".web.roblox.com"};
        return {
            from("ABCabc_-.!#$%&'*+^`|~", 1, 20),
            from("abcXYZ019!#$%&'()*+-./:<=>?@[]^_`{|}~", 0, 30),
            domains[below(4)],
            "/" + from("abc/=.%", 0, 20),
            below(2) == 0,
            below(3) == 0 ? -1 : static_cast<std::int64_t>(below(34560001))};
    }
    Start start() {
        Start start{url(), static_cast<SignIn>(below(3)), {}, {}, below(2) == 0};
        start.panel = below(2) == 0;
        if (start.sign_in == SignIn::kSet) start.sign_in_value = from("abcXYZ019_|", 1, 40);
        for (std::size_t n = below(kMaxPageCookies + 1); n > 0; --n) start.page_cookies.push_back(cookie());
        return start;
    }
    Control control() {
        switch (below(12)) {
        case 0: return Control::load_url(url());
        case 1: return Control::evaluate(from("abc();\n\t\"'", 0, 50));
        case 2: return Control::sign_in_set(from("abcXYZ019_|", 1, 40));
        case 3: return Control::set_cookie(cookie());
        case 4: return Control::delete_cookie(cookie());
        case 5: return Control::decide(static_cast<std::uint32_t>(1 + below(0xFFFFFFFEu)), below(2) == 0);
        case 6: return Control::navigation_policy(below(2) == 0);
        default: return Control::of(static_cast<ControlOp>(std::array{3, 5, 6, 7, 8}[below(5)]));
        }
    }
    Event event() {
        switch (below(8)) {
        case 6: return {.kind = EventKind::kLaunchLink, .text = "roblox-player:" + from("abc019+:%", 0, 40)};
        case 0: return {.kind = EventKind::kHybridCommand, .text = from("{}\":abc,\n", 1, 60)};
        case 1: return {.kind = EventKind::kSignIn, .text = from("abcXYZ019_|", 1, 40)};
        case 2:
            return {
                .kind = EventKind::kNavigationState,
                .state = {
                    static_cast<NavigationStage>(below(4)), below(2) == 0, below(2) == 0, below(3) ? page_url() : ""}};
        case 3:
            return {
                .kind = EventKind::kNavigationRequest,
                .request = {
                    static_cast<NavigationType>(below(6)), below(2) == 0, static_cast<std::uint8_t>(below(10)),
                    static_cast<std::uint8_t>(below(16)), static_cast<std::uint32_t>(1 + below(0xFFFFFFFEu)),
                    page_url()}};
        case 4: return {.kind = EventKind::kWebProcessTerminated, .reason = static_cast<TerminationReason>(below(4))};
        case 5: return {.kind = EventKind::kSignedOut};
        default: return {.kind = EventKind::kReady};
        }
    }
    std::string corrupt(std::string bytes) {
        const std::size_t at = below(bytes.size());
        char replacement;
        do replacement = static_cast<char>(below(256));
        while (replacement == bytes[at]);
        bytes[at] = replacement;
        return bytes;
    }

private:
    std::mt19937 random_;
};

template <typename T, typename Encode, typename Decode>
void check_codec(Corpus& corpus, const T& value, Encode encode, Decode decode) {
    const auto bytes = encode(value);
    ASSERT_TRUE(bytes);
    const auto decoded = decode(*bytes);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(*decoded, value);
    for (int i = 0; i < 8; ++i) {
        const std::string corrupted = corpus.corrupt(*bytes);
        const auto accepted = decode(corrupted);
        if (!accepted) continue;
        const auto again = encode(*accepted);
        ASSERT_TRUE(again) << "an accepted corruption must itself be a valid message";
        EXPECT_EQ(*again, corrupted) << "an accepted corruption must be the canonical encoding of what it decodes to";
    }
}

TEST(ProtocolPropertyTest, EveryCodecRoundTripsAndAcceptsOnlyCanonicalCorruptions) {
    Corpus corpus(20261118);
    for (int i = 0; i < 3000; ++i) {
        check_codec(corpus, corpus.cookie(), encode_cookie, decode_cookie);
        check_codec(corpus, corpus.start(), encode_start, decode_start);
        check_codec(corpus, corpus.control(), encode_control, decode_control);
        const Event event = corpus.event();
        check_codec(corpus, event, encode_event, decode_event);
        if (event.kind == EventKind::kNavigationState) {
            check_codec(corpus, event.state, encode_navigation_state, decode_navigation_state);
        }
        if (event.kind == EventKind::kNavigationRequest) {
            check_codec(corpus, event.request, encode_navigation_request, decode_navigation_request);
            check_codec(corpus, Decision{event.request.id, event.request.new_window}, encode_decision, decode_decision);
        }
    }
}

TEST(ProtocolPropertyTest, EveryHeaderCorruptionIsRejected) {
    Corpus corpus(99);
    for (int i = 0; i < 2000; ++i) {
        const std::string bytes =
            i % 2 ? encode_control(corpus.control()).value() : encode_event(corpus.event()).value();
        for (std::size_t at : {0u, 1u, 2u, 3u, 4u, 6u, 7u, 8u, 9u, 10u, 11u}) {
            std::string corrupted = bytes;
            corrupted[at] = static_cast<char>(static_cast<std::size_t>(static_cast<unsigned char>(corrupted[at])) ^
                                              (1 + corpus.below(255)));
            EXPECT_FALSE(i % 2 ? static_cast<bool>(decode_control(corrupted))
                               : static_cast<bool>(decode_event(corrupted)))
                << at;
        }
        EXPECT_FALSE(i % 2 ? static_cast<bool>(decode_control(bytes.substr(0, bytes.size() - 1)))
                           : static_cast<bool>(decode_event(bytes + "x")));
    }
}

}
}
