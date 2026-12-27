// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/proxy.h"
#include "support/environment.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace nightcap::network {
namespace {

using nightcap::test_support::MapEnvironment;

ProxyFields fields(std::string_view scheme, std::string_view host, std::string_view port,
                   std::string_view username = {}, std::string_view password = {}) {
    return ProxyFields{scheme, host, port, username, password};
}

bool unreserved(unsigned char byte) {
    return (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') ||
           byte == '-' || byte == '.' || byte == '_' || byte == '~';
}

std::string random_bytes(std::mt19937& engine, std::size_t length, bool allow_nul) {
    std::string text;
    while (text.size() < length) {
        const auto byte = static_cast<char>(engine() & 0xff);
        if (!allow_nul && byte == '\0') continue;
        text += byte;
    }
    return text;
}

std::string random_host(std::mt19937& engine) {
    static const std::vector<std::string> kLiterals = {
        "::1", "fe80::1", "2001:db8::42", "::ffff:192.0.2.1", "1:2:3:4:5:6:7:8"};
    if (engine() % 4 == 0) return kLiterals[engine() % kLiterals.size()];
    constexpr std::string_view kForbidden = "/\\@[]?#%:";
    std::string host;
    const std::size_t length = 1 + engine() % 24;
    while (host.size() < length) {
        const auto byte = static_cast<unsigned char>(engine() & 0xff);
        if (byte <= 0x20 || byte == 0x7f || kForbidden.find(static_cast<char>(byte)) != std::string_view::npos)
            continue;
        host += static_cast<char>(byte);
    }
    return host;
}

std::vector<Proxy> valid_corpus() {
    std::mt19937 engine(20261118);
    std::vector<Proxy> corpus;
    for (int i = 0; i < 2000; ++i) {
        Proxy proxy;
        proxy.scheme = engine() % 2 == 0 ? ProxyScheme::kHttp : ProxyScheme::kSocks5h;
        proxy.host = random_host(engine);
        proxy.port = static_cast<std::uint16_t>(1 + engine() % 65535);
        const std::size_t limit = proxy.scheme == ProxyScheme::kSocks5h ? 255 : 300;
        if (engine() % 3 != 0) {
            proxy.username = random_bytes(engine, 1 + engine() % limit, false);
            if (engine() % 2 == 0) proxy.password = random_bytes(engine, engine() % (limit + 1), false);
        }
        corpus.push_back(proxy);
    }
    corpus.push_back(Proxy{ProxyScheme::kHttp, "h", 1, "", ""});
    corpus.push_back(Proxy{ProxyScheme::kSocks5h, "h", 65535, std::string(255, 'u'), std::string(255, ':')});
    corpus.push_back(Proxy{ProxyScheme::kHttp, "proxy.example", 8080, "a:b@c", "%41/?#[]"});
    return corpus;
}

TEST(LocalProxyTest, AddsAProxyOnThisComputerOnce) {
    const Proxy proxy{ProxyScheme::kHttp, "localhost", 58443, "", ""};
    std::vector<std::string> environment = {"HOME=/home/a", "HTTPS_PROXY=http://127.0.0.1:1"};
    EXPECT_TRUE(add_local_proxy(proxy, environment));
    const std::vector<std::string> added = {
        "HOME=/home/a", "HTTPS_PROXY=http://127.0.0.1:58443", "NIGHTCAP_PROXY_ADDED=1"};
    EXPECT_EQ(environment, added);
    EXPECT_FALSE(add_local_proxy(proxy, environment));
    EXPECT_EQ(environment, added);
}

TEST(LocalProxyTest, KeepsAProxyTheStartAlreadyHad) {
    std::vector<std::string> environment = {"https_proxy=http://127.0.0.1:58443"};
    EXPECT_FALSE(add_local_proxy(Proxy{ProxyScheme::kHttp, "127.0.0.1", 58443, "", ""}, environment));
    EXPECT_EQ(environment.size(), 1U);
}

TEST(LocalProxyTest, LeavesOtherProxiesAlone) {
    std::vector<std::string> environment;
    EXPECT_FALSE(add_local_proxy(std::nullopt, environment));
    EXPECT_FALSE(add_local_proxy(Proxy{ProxyScheme::kHttp, "proxy.example", 3128, "", ""}, environment));
    EXPECT_FALSE(add_local_proxy(Proxy{ProxyScheme::kSocks5h, "127.0.0.1", 1080, "", ""}, environment));
    EXPECT_FALSE(add_local_proxy(Proxy{ProxyScheme::kHttp, "127.0.0.1", 8080, "me", "pw"}, environment));
    EXPECT_TRUE(environment.empty());
}

TEST(ProxySchemeTest, Names) {
    EXPECT_EQ(scheme_name(ProxyScheme::kHttp), "http");
    EXPECT_EQ(scheme_name(ProxyScheme::kSocks5h), "socks5h");
}

TEST(ParseProxyTest, SchemesAreCaseInsensitiveAndHttpsMeansHttpConnect) {
    for (const char* scheme : {"http", "HTTP", "Http", "https", "HTTPS", "hTtPs"}) {
        const auto proxy = parse_proxy(fields(scheme, "h", "1"));
        ASSERT_TRUE(proxy) << scheme;
        EXPECT_EQ(proxy->scheme, ProxyScheme::kHttp) << scheme;
    }
    for (const char* scheme : {"socks", "SOCKS", "socks5", "Socks5", "socks5h", "SOCKS5H"}) {
        const auto proxy = parse_proxy(fields(scheme, "h", "1"));
        ASSERT_TRUE(proxy) << scheme;
        EXPECT_EQ(proxy->scheme, ProxyScheme::kSocks5h) << scheme;
    }
    for (const char* scheme :
         {"", "ftp", "socks4", "socks4a", "socks5a", "http ", " http", "httpx", "h ttp", "direct"}) {
        EXPECT_FALSE(parse_proxy(fields(scheme, "h", "1"))) << scheme;
    }
}

TEST(ParseProxyTest, TheDefaultSchemeIsHttp) {
    ProxyFields input;
    input.host = "h";
    input.port = "8080";
    const auto proxy = parse_proxy(input);
    ASSERT_TRUE(proxy);
    EXPECT_EQ(*proxy, (Proxy{ProxyScheme::kHttp, "h", 8080, "", ""}));
}

TEST(ParseProxyTest, EveryHostByteIsClassified) {
    constexpr std::string_view kForbidden = "/\\@[]?#%";
    for (int value = 0; value < 256; ++value) {
        const auto byte = static_cast<unsigned char>(value);
        const std::string host = std::string("a") + static_cast<char>(byte) + "b";
        const bool expected = byte > 0x20 && byte != 0x7f && byte != ':' &&
                              kForbidden.find(static_cast<char>(byte)) == std::string_view::npos;
        EXPECT_EQ(parse_proxy(fields("http", host, "1")).has_value(), expected) << value;
        const std::string alone(1, static_cast<char>(byte));
        EXPECT_EQ(parse_proxy(fields("http", alone, "1")).has_value(), expected) << value;
    }
}

TEST(ParseProxyTest, HostRules) {
    EXPECT_FALSE(parse_proxy(fields("http", "", "1")));
    EXPECT_FALSE(parse_proxy(fields("http", "a://b", "1")));
    EXPECT_FALSE(parse_proxy(fields("http", "user@host", "1")));
    EXPECT_TRUE(parse_proxy(fields("http", "proxy.example.com", "1")));
    EXPECT_TRUE(parse_proxy(fields("http", "192.0.2.1", "1")));
    EXPECT_TRUE(parse_proxy(fields("http", "\xc3\xa9xample", "1")));
    for (const char* literal : {"::1", "::", "fe80::1", "2001:db8::1", "::ffff:192.0.2.1", "1:2:3:4:5:6:7:8"}) {
        const auto proxy = parse_proxy(fields("http", literal, "1"));
        ASSERT_TRUE(proxy) << literal;
        EXPECT_EQ(proxy->host, literal);
    }
    for (const char* bad : {"[::1]", "host:80", "1:2", ":::", "1:2:3:4:5:6:7:8:9", "::g"}) {
        EXPECT_FALSE(parse_proxy(fields("http", bad, "1"))) << bad;
    }
}

TEST(ParseProxyTest, PortsAreDecimalFrom1To65535) {
    for (int value = 0; value <= 70000; ++value) {
        const auto proxy = parse_proxy(fields("http", "h", std::to_string(value)));
        ASSERT_EQ(proxy.has_value(), value >= 1 && value <= 65535) << value;
        if (proxy) {
            EXPECT_EQ(proxy->port, value);
        }
    }
    const auto padded = parse_proxy(fields("http", "h", "0000080"));
    ASSERT_TRUE(padded);
    EXPECT_EQ(padded->port, 80);
    EXPECT_TRUE(parse_proxy(fields("http", "h", "00065535")));
    for (const char* bad :
         {"", "+80", "-1", " 80", "80 ", "8 0", "8a", "0x50", "00000", "65536", "4294967376",
          "99999999999999999999999999", "\xd9\xa1"}) {
        EXPECT_FALSE(parse_proxy(fields("http", "h", bad))) << bad;
    }
}

TEST(ParseProxyTest, CredentialRules) {
    using namespace std::string_view_literals;
    EXPECT_TRUE(parse_proxy(fields("http", "h", "1", "user", "")));
    EXPECT_TRUE(parse_proxy(fields("http", "h", "1", "user", "pass")));
    EXPECT_FALSE(parse_proxy(fields("http", "h", "1", "", "pass")));
    EXPECT_FALSE(parse_proxy(fields("http", "h", "1", "us\0er"sv, "")));
    EXPECT_FALSE(parse_proxy(fields("http", "h", "1", "user", "pa\0ss"sv)));
    const std::string at_limit(255, 'x');
    const std::string over_limit(256, 'x');
    EXPECT_TRUE(parse_proxy(fields("socks5", "h", "1", at_limit, at_limit)));
    EXPECT_FALSE(parse_proxy(fields("socks5", "h", "1", over_limit, "")));
    EXPECT_FALSE(parse_proxy(fields("socks5", "h", "1", "u", over_limit)));
    EXPECT_TRUE(parse_proxy(fields("http", "h", "1", over_limit, over_limit)));
    const auto proxy = parse_proxy(fields("socks5h", "h", "1080", "user:x", "p@ss"));
    ASSERT_TRUE(proxy);
    EXPECT_EQ(*proxy, (Proxy{ProxyScheme::kSocks5h, "h", 1080, "user:x", "p@ss"}));
}

TEST(ProxyFromEnvironmentTest, NeedsAHostAndAPort) {
    EXPECT_FALSE(proxy_from_environment(MapEnvironment()));
    EXPECT_FALSE(proxy_from_environment(MapEnvironment({{"NIGHTCAP_HTTP_PROXY_PORT", "8080"}})));
    EXPECT_FALSE(proxy_from_environment(
        MapEnvironment({{"NIGHTCAP_HTTP_PROXY_HOST", ""}, {"NIGHTCAP_HTTP_PROXY_PORT", "8080"}})));
    EXPECT_FALSE(proxy_from_environment(MapEnvironment({{"NIGHTCAP_HTTP_PROXY_HOST", "h"}})));
    EXPECT_FALSE(
        proxy_from_environment(MapEnvironment({{"NIGHTCAP_HTTP_PROXY_HOST", "h"}, {"NIGHTCAP_HTTP_PROXY_PORT", ""}})));
    EXPECT_FALSE(proxy_from_environment(
        MapEnvironment({{"NIGHTCAP_HTTP_PROXY_HOST", "h"}, {"NIGHTCAP_HTTP_PROXY_PORT", "http"}})));
}

TEST(ProxyFromEnvironmentTest, DefaultsToHttpAndPassesEveryField) {
    const auto plain = proxy_from_environment(
        MapEnvironment({{"NIGHTCAP_HTTP_PROXY_HOST", "h"}, {"NIGHTCAP_HTTP_PROXY_PORT", "3128"}}));
    ASSERT_TRUE(plain);
    EXPECT_EQ(*plain, (Proxy{ProxyScheme::kHttp, "h", 3128, "", ""}));
    const auto empty_scheme = proxy_from_environment(MapEnvironment(
        {{"NIGHTCAP_HTTP_PROXY_HOST", "h"}, {"NIGHTCAP_HTTP_PROXY_PORT", "3128"}, {"NIGHTCAP_HTTP_PROXY_SCHEME", ""}}));
    ASSERT_TRUE(empty_scheme);
    EXPECT_EQ(empty_scheme->scheme, ProxyScheme::kHttp);
    const auto full = proxy_from_environment(MapEnvironment(
        {{"NIGHTCAP_HTTP_PROXY_HOST", "::1"},
         {"NIGHTCAP_HTTP_PROXY_PORT", "1080"},
         {"NIGHTCAP_HTTP_PROXY_SCHEME", "SOCKS5"},
         {"NIGHTCAP_HTTP_PROXY_USERNAME", "me"},
         {"NIGHTCAP_HTTP_PROXY_PASSWORD", "secret"}}));
    ASSERT_TRUE(full);
    EXPECT_EQ(*full, (Proxy{ProxyScheme::kSocks5h, "::1", 1080, "me", "secret"}));
    EXPECT_FALSE(proxy_from_environment(MapEnvironment(
        {{"NIGHTCAP_HTTP_PROXY_HOST", "h"},
         {"NIGHTCAP_HTTP_PROXY_PORT", "1"},
         {"NIGHTCAP_HTTP_PROXY_SCHEME", "ftp"}})));
    EXPECT_FALSE(proxy_from_environment(MapEnvironment(
        {{"NIGHTCAP_HTTP_PROXY_HOST", "h"},
         {"NIGHTCAP_HTTP_PROXY_PORT", "1"},
         {"NIGHTCAP_HTTP_PROXY_PASSWORD", "orphan"}})));
}

TEST(PercentTest, KnownVectors) {
    EXPECT_EQ(percent_encode(""), "");
    EXPECT_EQ(percent_encode("AZaz09-._~"), "AZaz09-._~");
    EXPECT_EQ(percent_encode("a b"), "a%20b");
    EXPECT_EQ(percent_encode("a:b@c/d%"), "a%3Ab%40c%2Fd%25");
    EXPECT_EQ(percent_encode(std::string("\0\xff", 2)), "%00%FF");
    EXPECT_EQ(percent_decode("a%3ab%3A%2f%2F"), "a:b://");
    EXPECT_EQ(percent_decode("plain+text:@"), "plain+text:@");
    EXPECT_EQ(percent_decode(""), "");
    for (const char* malformed : {"%", "%4", "%G0", "%0G", "a%", "a%2", "%%41", "%-1", "% 1"}) {
        EXPECT_FALSE(percent_decode(malformed)) << malformed;
    }
}

TEST(PercentTest, EverySingleByteRoundTrips) {
    for (int value = 0; value < 256; ++value) {
        const std::string byte(1, static_cast<char>(value));
        const std::string encoded = percent_encode(byte);
        EXPECT_EQ(encoded.size(), unreserved(static_cast<unsigned char>(value)) ? 1u : 3u) << value;
        EXPECT_EQ(percent_decode(encoded), byte) << value;
    }
}

TEST(PercentTest, RandomStringsRoundTripAndEncodeToASafeAlphabet) {
    std::mt19937 engine(4242);
    for (int i = 0; i < 3000; ++i) {
        const std::string bytes = random_bytes(engine, engine() % 64, true);
        const std::string encoded = percent_encode(bytes);
        for (const char c : encoded) {
            const auto byte = static_cast<unsigned char>(c);
            EXPECT_TRUE(unreserved(byte) || c == '%' || (c >= 'A' && c <= 'F')) << static_cast<int>(byte);
        }
        for (std::size_t at = encoded.find('%'); at != std::string::npos; at = encoded.find('%', at + 1)) {
            ASSERT_LE(at + 2, encoded.size() - 1);
            for (const char digit : encoded.substr(at + 1, 2)) {
                EXPECT_TRUE((digit >= '0' && digit <= '9') || (digit >= 'A' && digit <= 'F'));
            }
        }
        ASSERT_EQ(percent_decode(encoded), bytes);
    }
}

TEST(ProxyUrlTest, Shapes) {
    const Proxy plain{ProxyScheme::kHttp, "proxy", 3128, "", ""};
    EXPECT_EQ(proxy_url(plain), "http://proxy:3128");
    EXPECT_EQ(proxy_url(plain, Credentials::kInclude), "http://proxy:3128");
    const Proxy secured{ProxyScheme::kSocks5h, "::1", 1080, "me@x", "p:w"};
    EXPECT_EQ(proxy_url(secured), "socks5h://[::1]:1080");
    EXPECT_EQ(proxy_url(secured, Credentials::kInclude), "socks5h://me%40x:p%3Aw@[::1]:1080");
    const Proxy no_password{ProxyScheme::kHttp, "h", 1, "u", ""};
    EXPECT_EQ(proxy_url(no_password, Credentials::kInclude), "http://u:@h:1");
}

TEST(ProxyUrlTest, EveryValidProxyRoundTripsThroughItsUrl) {
    for (const Proxy& proxy : valid_corpus()) {
        const auto valid = parse_proxy(
            fields(scheme_name(proxy.scheme), proxy.host, std::to_string(proxy.port), proxy.username, proxy.password));
        ASSERT_TRUE(valid);
        ASSERT_EQ(*valid, proxy);
        std::string why = "untouched";
        const auto parsed = parse_proxy_uri(proxy_url(proxy, Credentials::kInclude), &why);
        ASSERT_TRUE(parsed) << proxy_url(proxy, Credentials::kInclude) << " " << why;
        EXPECT_EQ(*parsed, proxy);
        EXPECT_EQ(why, "untouched");
        const auto without = parse_proxy_uri(proxy_url(proxy), nullptr);
        ASSERT_TRUE(without);
        EXPECT_EQ(*without, (Proxy{proxy.scheme, proxy.host, proxy.port, "", ""}));
    }
}

TEST(ParseProxyTest, IPv6ZonesAreAcceptedOnlyOnIPv6Literals) {
    for (const char* host : {"fe80::1%eth0", "fe80::1%1", "fe80::1%wlp3s0.5", "fe80::1%a-b_c~d"}) {
        EXPECT_TRUE(parse_proxy(fields("http", host, "1"))) << host;
    }
    for (const char* host :
         {"fe80::1%", "fe80::1%eth 0", "fe80::1%eth/0", "fe80::1%e%th0", "fe80::1%25%eth", "proxy%eth0",
          "192.0.2.1%eth0", "%eth0", "fe80::zz%eth0", "fe80::1%eth:0"}) {
        EXPECT_FALSE(parse_proxy(fields("http", host, "1"))) << host;
    }
}

TEST(ProxyUrlTest, ZonesAreEncodedAndDecodedAsRfc6874) {
    const Proxy zoned{ProxyScheme::kHttp, "fe80::1%eth0", 3128, "", ""};
    EXPECT_EQ(proxy_url(zoned), "http://[fe80::1%25eth0]:3128");
    EXPECT_EQ(parse_proxy_uri(proxy_url(zoned), nullptr), zoned);
    EXPECT_EQ(parse_proxy_uri("http://[fe80::1%eth0]:3128", nullptr), zoned);
    const Proxy leading{ProxyScheme::kSocks5h, "fe80::1%25x", 1080, "u", "p"};
    EXPECT_EQ(parse_proxy_uri(proxy_url(leading, Credentials::kInclude), nullptr), leading);
}

constexpr std::string_view kNoHostAndPort = "system proxy has no valid host and port";
constexpr std::string_view kUnsupported = "system proxy must use HTTP, HTTPS, or SOCKS5";

std::string why_of(std::string_view uri) {
    std::string why;
    EXPECT_FALSE(parse_proxy_uri(uri, &why)) << uri;
    return why;
}

TEST(ParseProxyUriTest, StructuralFailures) {
    for (const char* uri :
         {"",
          "proxy:8080",
          "http:/proxy:8080",
          "http://",
          "http://proxy",
          "http://:8080",
          "http://proxy:",
          "http://u:p@:8080",
          "http://[::1",
          "http://[::1]",
          "http://[::1]8080",
          "http://[::1]x:8080",
          "http://[]:8080",
          "http://[proxy]:8080",
          "http://pro]xy:8080",
          "http://pro[xy:8080",
          "http://[::1]]:8080",
          "http:///proxy:8080",
          "http://proxy/:8080",
          "http://proxy:0",
          "http://proxy:65536",
          "http://proxy:http",
          "http://pro xy:8080",
          "http://a:b:8080",
          "http://[bad::host:80]:80",
          "http://[fe80::1%25]:80"}) {
        EXPECT_EQ(why_of(uri), kNoHostAndPort) << uri;
    }
}

TEST(ParseProxyUriTest, UnsupportedSchemes) {
    for (const char* uri : {"ftp://proxy:8080", "://proxy:8080", "socks4://proxy:1080", "ftp://pro xy:0"}) {
        EXPECT_EQ(why_of(uri), kUnsupported) << uri;
    }
}

TEST(ParseProxyUriTest, BadCredentials) {
    for (const char* uri :
         {"http://%zz@proxy:8080", "http://u:%4@proxy:8080", "http://:p@proxy:8080", "http://u%00:p@proxy:8080"}) {
        EXPECT_EQ(why_of(uri), "system proxy has invalid credentials") << uri;
    }
}

TEST(ParseProxyUriTest, AcceptedShapes) {
    const auto with_path = parse_proxy_uri("HTTPS://proxy.example:3128/path?q=1#frag", nullptr);
    ASSERT_TRUE(with_path);
    EXPECT_EQ(*with_path, (Proxy{ProxyScheme::kHttp, "proxy.example", 3128, "", ""}));
    for (const char* uri : {"http://h:1?x", "http://h:1#x", "http://h:1/"}) {
        EXPECT_TRUE(parse_proxy_uri(uri, nullptr)) << uri;
    }
    const auto bare_v6 = parse_proxy_uri("socks://::1:1080", nullptr);
    ASSERT_TRUE(bare_v6);
    EXPECT_EQ(*bare_v6, (Proxy{ProxyScheme::kSocks5h, "::1", 1080, "", ""}));
    const auto bracketed = parse_proxy_uri("socks5h://[fe80::1]:1080", nullptr);
    ASSERT_TRUE(bracketed);
    EXPECT_EQ(bracketed->host, "fe80::1");
    const auto credentials = parse_proxy_uri("http://us%3Aer:p%40ss:x@h:1", nullptr);
    ASSERT_TRUE(credentials);
    EXPECT_EQ(credentials->username, "us:er");
    EXPECT_EQ(credentials->password, "p@ss:x");
    const auto last_at = parse_proxy_uri("http://a@b@h:1", nullptr);
    ASSERT_TRUE(last_at);
    EXPECT_EQ(last_at->username, "a@b");
    EXPECT_EQ(last_at->host, "h");
    const auto user_only = parse_proxy_uri("http://user@h:1", nullptr);
    ASSERT_TRUE(user_only);
    EXPECT_EQ(user_only->username, "user");
    EXPECT_EQ(user_only->password, "");
    const auto at_in_path = parse_proxy_uri("http://h:1/a@b", nullptr);
    ASSERT_TRUE(at_in_path);
    EXPECT_EQ(at_in_path->username, "");
}

TEST(ParseProxyUriTest, ANullWhyIsAllowed) {
    EXPECT_FALSE(parse_proxy_uri("nonsense", nullptr));
    EXPECT_FALSE(parse_proxy_uri("ftp://h:1", nullptr));
}

Result<std::optional<Proxy>> choose(std::vector<std::string> candidates) { return select_system_proxy(candidates); }

TEST(SelectSystemProxyTest, AnEmptyListHasNoConnectionMethod) {
    const auto result = choose({});
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().message, "system proxy resolver returned no connection method");
}

TEST(SelectSystemProxyTest, DirectMeansNoProxy) {
    for (const char* direct : {"direct://", "DIRECT://", "Direct://"}) {
        const auto result = choose({direct, "http://h:1"});
        ASSERT_TRUE(result) << direct;
        EXPECT_FALSE(result->has_value()) << direct;
    }
    const auto not_exact = choose({"direct://x"});
    ASSERT_FALSE(not_exact);
    EXPECT_EQ(not_exact.error().message, kNoHostAndPort);
    const auto spaced = choose({"direct:// "});
    ASSERT_FALSE(spaced);
}

TEST(SelectSystemProxyTest, TheFirstUsableCandidateWins) {
    const auto result = choose({"ftp://h:1", "socks5://s:1080", "http://h:3128"});
    ASSERT_TRUE(result);
    ASSERT_TRUE(result->has_value());
    EXPECT_EQ(**result, (Proxy{ProxyScheme::kSocks5h, "s", 1080, "", ""}));
    const auto before_direct = choose({"http://h:3128", "direct://"});
    ASSERT_TRUE(before_direct);
    ASSERT_TRUE(before_direct->has_value());
    EXPECT_EQ((*before_direct)->host, "h");
}

TEST(SelectSystemProxyTest, AuthenticatedCandidatesAreSkipped) {
    const auto only = choose({"http://user:pass@h:3128"});
    ASSERT_FALSE(only);
    EXPECT_EQ(only.error().message, "authenticated system proxies are not supported");
    const auto user_only = choose({"http://user@h:3128"});
    ASSERT_FALSE(user_only);
    EXPECT_EQ(user_only.error().message, "authenticated system proxies are not supported");
    const auto next = choose({"http://user:pass@h:3128", "http://other:8080"});
    ASSERT_TRUE(next);
    ASSERT_TRUE(next->has_value());
    EXPECT_EQ(**next, (Proxy{ProxyScheme::kHttp, "other", 8080, "", ""}));
}

TEST(SelectSystemProxyTest, TheLastRejectionIsReported) {
    const auto unsupported_last = choose({"nonsense", "ftp://h:1"});
    ASSERT_FALSE(unsupported_last);
    EXPECT_EQ(unsupported_last.error().message, kUnsupported);
    const auto structural_last = choose({"ftp://h:1", "nonsense"});
    ASSERT_FALSE(structural_last);
    EXPECT_EQ(structural_last.error().message, kNoHostAndPort);
    const auto authenticated_last = choose({"ftp://h:1", "http://u@h:1"});
    ASSERT_FALSE(authenticated_last);
    EXPECT_EQ(authenticated_last.error().message, "authenticated system proxies are not supported");
}

}
}
