// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/auth/cookie_jar.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

namespace nightcap::auth {
namespace {

static_assert(!std::is_copy_constructible_v<CookieJar>);
static_assert(!std::is_copy_assignable_v<CookieJar>);
static_assert(std::is_nothrow_move_constructible_v<CookieJar>);

Cookie make(std::string name, std::string value, std::string domain = "www.roblox.com", std::string path = "/",
            std::int64_t expires = 0) {
    Cookie cookie;
    cookie.name = std::move(name);
    cookie.value = std::move(value);
    cookie.domain = std::move(domain);
    cookie.path = std::move(path);
    cookie.expires = expires;
    return cookie;
}

std::vector<Cookie> replaced(std::vector<Cookie> cookies, std::int64_t now = 1000) {
    CookieJar jar;
    jar.replace(std::move(cookies), now);
    return jar.cookies();
}

std::vector<Cookie> parsed_entry(const std::string& entry) {
    return CookieJar::parse(R"({"version":1,"cookies":[)" + entry + "]}").cookies();
}

TEST(CookieJar, RoundTripsEveryField) {
    Cookie first = make("RBXEventTrackerV2", "browserid=1", ".roblox.com", "/", 4102444800);
    first.secure = true;
    Cookie second = make("pref", "a b", "example.com", "/sub", 0);
    second.host_only = true;
    CookieJar jar;
    jar.replace({first, second}, 1000);
    const CookieJar again = CookieJar::parse(jar.serialize());
    EXPECT_EQ(again.cookies(), (std::vector<Cookie>{first, second}));
}

TEST(CookieJar, KeepsStudiosSemicolonCookieList) {
    const Cookie list =
        make("/RobloxStudioAuth/Cookies", ".ROBLOSECURITY;rbx-ip2;", "www.roblox.com", "/RobloxStudioAuth", 4102444800);
    CookieJar jar;
    jar.replace({list}, 1000);
    EXPECT_EQ(CookieJar::parse(jar.serialize()).cookies(), (std::vector<Cookie>{list}));
}

TEST(CookieJar, SerializeWritesAllSevenFields) {
    CookieJar jar;
    jar.replace({make("a", "", "x.com", "/")}, 1000);
    const std::string text = jar.serialize();
    for (const char* field :
         {R"("name":"a")", R"("value":"")", R"("domain":"x.com")", R"("path":"/")", R"("host_only":false)",
          R"("secure":false)", R"("expires":0)", R"("version":1)"}) {
        EXPECT_NE(text.find(field), std::string::npos) << field << " in " << text;
    }
}

TEST(CookieJar, ReadsTheDocumentedFormat) {
    const auto cookies = parsed_entry(
        R"({"name":"n","value":"v","domain":"d.com","path":"/p","host_only":true,"secure":true,"expires":42})");
    ASSERT_EQ(cookies.size(), 1u);
    EXPECT_EQ(cookies[0].name, "n");
    EXPECT_EQ(cookies[0].value, "v");
    EXPECT_EQ(cookies[0].domain, "d.com");
    EXPECT_EQ(cookies[0].path, "/p");
    EXPECT_TRUE(cookies[0].host_only);
    EXPECT_TRUE(cookies[0].secure);
    EXPECT_EQ(cookies[0].expires, 42);
}

TEST(CookieJar, BadDocumentsGiveAnEmptyJar) {
    for (const char* text :
         {"", "not json", "[]", "42", R"({"version":1})", R"({"cookies":{}})", R"({"cookies":"x"})"}) {
        EXPECT_TRUE(CookieJar::parse(text).cookies().empty()) << text;
    }
}

TEST(CookieJar, SkipsEntriesThatAreNotObjectsOrHaveWrongTypes) {
    EXPECT_TRUE(parsed_entry("1").empty());
    EXPECT_TRUE(parsed_entry(R"("x")").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":1,"domain":"d.com","path":"/"})").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":"n","value":2,"domain":"d.com","path":"/"})").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":"n","domain":"d.com","path":"/","secure":"yes"})").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":"n","domain":"d.com","path":"/","host_only":1})").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":"n","domain":"d.com","path":"/","expires":1.5})").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":"n","domain":"d.com","path":"/","expires":"5"})").empty());
    EXPECT_EQ(parsed_entry(R"(1,{"name":"n","domain":"d.com","path":"/"})").size(), 1u);
}

TEST(CookieJar, MissingFieldsTakeDefaultsAndUnknownFieldsAreIgnored) {
    const auto cookies = parsed_entry(R"({"name":"n","domain":"d.com","path":"/","extra":[1,2]})");
    ASSERT_EQ(cookies.size(), 1u);
    EXPECT_EQ(cookies[0], make("n", "", "d.com", "/", 0));
    EXPECT_TRUE(parsed_entry(R"({"value":"v","domain":"d.com","path":"/"})").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":"n","path":"/"})").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":"n","domain":"d.com"})").empty());
}

TEST(CookieJar, ExpiresMustBeANonNegativeInt64) {
    EXPECT_TRUE(parsed_entry(R"({"name":"n","domain":"d.com","path":"/","expires":-1})").empty());
    EXPECT_TRUE(parsed_entry(R"({"name":"n","domain":"d.com","path":"/","expires":9223372036854775808})").empty());
    const auto largest = parsed_entry(R"({"name":"n","domain":"d.com","path":"/","expires":9223372036854775807})");
    ASSERT_EQ(largest.size(), 1u);
    EXPECT_EQ(largest[0].expires, std::numeric_limits<std::int64_t>::max());
    EXPECT_TRUE(replaced({make("n", "v", "d.com", "/", -5)}).empty());
}

TEST(CookieJar, DomainIsLowercasedAndPathMustBeAbsolute) {
    const auto cookies = replaced({make("n", "v", "WWW.Roblox.COM", "/")});
    ASSERT_EQ(cookies.size(), 1u);
    EXPECT_EQ(cookies[0].domain, "www.roblox.com");
    EXPECT_EQ(parsed_entry(R"({"name":"n","domain":"D.COM","path":"/"})").at(0).domain, "d.com");
    EXPECT_TRUE(replaced({make("n", "v", "", "/")}).empty());
    EXPECT_TRUE(replaced({make("n", "v", "d.com", "")}).empty());
    EXPECT_TRUE(replaced({make("n", "v", "d.com", "p")}).empty());
}

TEST(CookieJar, NameRules) {
    EXPECT_TRUE(replaced({make("", "v")}).empty());
    for (const char* bad : {"a=b", "a;b", "a,b", "a b", "a\tb", "a\x7f", "a\x80"}) {
        EXPECT_TRUE(replaced({make(bad, "v")}).empty()) << bad;
    }
    EXPECT_EQ(replaced({make("!#$%&'()*+-./09:<>?@AZ[]^_`az{|}~", "v")}).size(), 1u);
}

TEST(CookieJar, ValueRules) {
    for (const char* bad : {"a\nb", "a\rb", "a\x1f", "a\x7f"}) {
        EXPECT_TRUE(replaced({make("n", bad)}).empty()) << bad;
    }
    EXPECT_EQ(replaced({make("n", "a b,c=\"d\";e")}).size(), 1u);
    EXPECT_EQ(replaced({make("n", "caf\xc3\xa9")}).size(), 1u);
    EXPECT_EQ(replaced({make("n", "")}).size(), 1u);
}

TEST(CookieJar, NameAndValueFitIn4096Bytes) {
    EXPECT_EQ(replaced({make("n", std::string(4094, 'v'))}).size(), 1u);
    EXPECT_TRUE(replaced({make("n", std::string(4095, 'v'))}).empty());
}

TEST(CookieJar, KeepsAtMost180Cookies) {
    std::vector<Cookie> many;
    for (int i = 0; i < 200; ++i) many.push_back(make("c" + std::to_string(i), "v"));
    const auto kept = replaced(many);
    ASSERT_EQ(kept.size(), 180u);
    EXPECT_EQ(kept.front().name, "c0");
    EXPECT_EQ(kept.back().name, "c179");
    CookieJar jar;
    jar.replace(many, 1000);
    std::string text = R"({"cookies":[)";
    for (int i = 0; i < 200; ++i) {
        text += (i ? "," : "") + std::string(R"({"name":"c)") + std::to_string(i) + R"(","domain":"d.com","path":"/"})";
    }
    text += "]}";
    EXPECT_EQ(CookieJar::parse(text).cookies().size(), 180u);
}

TEST(CookieJar, SignInCookieIsOnlyAMarker) {
    const auto kept = replaced({make(std::string(kSignInCookie), "_|secret", ".roblox.com")});
    ASSERT_EQ(kept.size(), 1u);
    EXPECT_EQ(kept[0].value, "");
    EXPECT_TRUE(
        parsed_entry(R"({"name":".ROBLOSECURITY","value":"_|secret","domain":".roblox.com","path":"/"})").empty());
    EXPECT_EQ(parsed_entry(R"({"name":".ROBLOSECURITY","value":"","domain":".roblox.com","path":"/"})").size(), 1u);
    CookieJar jar;
    jar.replace({make(std::string(kSignInCookie), "_|secret", ".roblox.com")}, 1000);
    EXPECT_EQ(jar.serialize().find("_|secret"), std::string::npos);
}

TEST(CookieJar, ParseKeepsExpiredCookiesButReplaceDropsThem) {
    const auto parsed = parsed_entry(R"({"name":"old","domain":"d.com","path":"/","expires":1})");
    EXPECT_EQ(parsed.size(), 1u);
    const auto kept = replaced({make("old", "v", "d.com", "/", 1), make("edge", "v", "d.com", "/", 1000),
                                make("later", "v", "d.com", "/", 1001), make("session", "v", "d.com", "/", 0)},
                               1000);
    ASSERT_EQ(kept.size(), 2u);
    EXPECT_EQ(kept[0].name, "later");
    EXPECT_EQ(kept[1].name, "session");
}

TEST(CookieJar, ReplaceDiscardsTheOldList) {
    CookieJar jar;
    jar.replace({make("a", "1")}, 1000);
    jar.replace({make("b", "2")}, 1000);
    ASSERT_EQ(jar.cookies().size(), 1u);
    EXPECT_EQ(jar.cookies()[0].name, "b");
}

TEST(CookieJar, MoveTransfersTheCookies) {
    CookieJar jar;
    jar.replace({make("a", "1")}, 1000);
    CookieJar moved(std::move(jar));
    EXPECT_EQ(moved.cookies().size(), 1u);
    CookieJar target;
    target.replace({make("b", "2")}, 1000);
    target = std::move(moved);
    ASSERT_EQ(target.cookies().size(), 1u);
    EXPECT_EQ(target.cookies()[0].name, "a");
}

TEST(CookieJar, CookiesThatAreNotUtf8AreLeftOutOfTheFile) {
    CookieJar jar;
    jar.replace({make("bad", "\xff\xfe"), make("good", "v")}, 1000);
    const CookieJar again = CookieJar::parse(jar.serialize());
    ASSERT_EQ(again.cookies().size(), 1u);
    EXPECT_EQ(again.cookies()[0].name, "good");
}

}
}
