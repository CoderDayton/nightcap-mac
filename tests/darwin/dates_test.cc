// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/stat.h>

#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>

#include "darwin/foundation/fnd.h"
#include "darwin/objc/objc_runtime.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"

namespace nightcap::darwin {
void ensure_foundation_defined();
namespace {

using fnd::msg;
using objc::Id;

class DarwinDates : public ::testing::Test {
protected:
    void SetUp() override {
        // Month and day names come from the C library; this keeps them English.
        setenv("LC_ALL", "en_US", 1);
        attach_thread();
        ensure_foundation_defined();
        pool_ = make("NSAutoreleasePool");
    }
    void TearDown() override { msg<void>(pool_, "drain"); }

    static Id cls(const char* name) { return fnd::as_id(objc::class_named(name)); }
    static Id make(const char* name) { return msg(msg(cls(name), "alloc"), "init"); }
    static Id text(const std::string& value) { return fnd::string_utf8(value); }
    static Id date(double unix_seconds) { return msg(cls("NSDate"), "dateWithTimeIntervalSince1970:", unix_seconds); }
    static Id zone(std::int64_t offset) { return msg(cls("NSTimeZone"), "timeZoneForSecondsFromGMT:", offset); }

    // A formatter in GMT+5:30, an offset with minutes.
    Id formatter(const std::string& format, Id in = nullptr) {
        Id f = make("NSDateFormatter");
        msg<void>(f, "setTimeZone:", in != nullptr ? in : zone(19800));
        msg<void>(f, "setDateFormat:", text(format));
        formatters_.push_back(f);
        return f;
    }
    std::string format(const std::string& pattern, double unix_seconds, Id in = nullptr) {
        return fnd::utf8_of(msg(formatter(pattern, in), "stringFromDate:", date(unix_seconds)));
    }
    Id parse(const std::string& pattern, const std::string& value, Id in = nullptr) {
        return msg(formatter(pattern, in), "dateFromString:", text(value));
    }
    static double unix_of(Id d) { return msg<double>(d, "timeIntervalSince1970"); }

    ~DarwinDates() override {
        for (Id f : formatters_) objc::release(f);
    }

    Id pool_ = nullptr;
    std::vector<Id> formatters_;
};

constexpr double kMoment = 1700000000.123;  // 2023-11-14 22:13:20.123 UTC, a Tuesday; Wednesday in GMT+5:30

TEST_F(DarwinDates, TheInstallerTimestampFormat) {
    EXPECT_EQ(format("yyyy-MM-dd_HH:mm:ss.SSS", kMoment), "2023-11-15_03:43:20.123");
    Id local = msg(cls("NSTimeZone"), "localTimeZone");
    Id f = formatter("yyyy-MM-dd_HH:mm:ss.SSS", local);
    EXPECT_EQ(fnd::utf8_of(msg(f, "dateFormat")), "yyyy-MM-dd_HH:mm:ss.SSS");
    EXPECT_EQ(msg(f, "timeZone"), local);
    EXPECT_EQ(fnd::utf8_of(msg(f, "stringFromDate:", date(kMoment))).size(), 23u);
}

TEST_F(DarwinDates, ALocaleKeepsAnExplicitFormat) {
    Id f = formatter("");
    msg<void>(f, "setDateStyle:", std::uint64_t{1});
    msg<void>(f, "setDateFormat:", text("yyyy"));
    msg<void>(f, "setLocale:", msg(cls("NSLocale"), "currentLocale"));
    EXPECT_EQ(fnd::utf8_of(msg(f, "dateFormat")), "yyyy");
}

TEST_F(DarwinDates, FormatsEveryCommonField) {
    EXPECT_EQ(format("EEEE, MMMM d, y 'at' h:mm:ss a zzzz", kMoment),
              "Wednesday, November 15, 2023 at 3:43:20 AM GMT+05:30");
    EXPECT_EQ(format("G yy QQQ QQQQ MMM LLLLL D w W F e c E EEEEE", kMoment),
              "AD 23 Q4 4th quarter Nov N 319 46 3 3 4 4 Wed W");
    EXPECT_EQ(format("H HH h K k m s S SS SSSS A", kMoment), "3 03 3 3 3 43 20 1 12 1230 13400123");
    EXPECT_EQ(format("Z ZZZZ ZZZZZ X XX XXX x O OOOO z", kMoment),
              "+0530 GMT+05:30 +05:30 +0530 +0530 +05:30 +0530 GMT+5:30 GMT+05:30 GMT+5:30");
    EXPECT_EQ(format("X ZZZZZ Z O", kMoment, zone(0)), "Z Z +0000 GMT");
    EXPECT_EQ(format("'o''clock' '' hh 'yyyy'", kMoment), "o'clock ' 03 yyyy");
    EXPECT_EQ(format("a h", kMoment + 12 * 3600), "PM 3");
    EXPECT_EQ(format("h a k", 1699986600, zone(0)), "6 PM 18") << "2023-11-14 18:30";
}

TEST_F(DarwinDates, WeekYearFollowsTheWeekHoldingJanuaryFirst) {
    // 2024-12-31 12:00 UTC is a Tuesday in the week of 2025-01-01.
    EXPECT_EQ(format("y Y-ww", 1735646400, zone(0)), "2024 2025-01");
    EXPECT_EQ(format("Y-ww D", 1735732800, zone(0)), "2025-01 1") << "2025-01-01";
    EXPECT_EQ(format("y G", -62135596800.0 - 86400, zone(0)), "1 BC") << "the day before 0001-01-01";
}

TEST_F(DarwinDates, ZonesAnswerPerDate) {
    Id chicago = msg(cls("NSTimeZone"), "timeZoneWithName:", text("America/Chicago"));
    ASSERT_NE(chicago, nullptr);
    EXPECT_EQ(msg<std::int64_t>(chicago, "secondsFromGMTForDate:", date(1689000000)), -18000) << "July";
    EXPECT_EQ(msg<std::int64_t>(chicago, "secondsFromGMTForDate:", date(kMoment)), -21600) << "November";
    EXPECT_EQ(format("z zzzz VV VVV VVVV", 1689000000, chicago), "CDT GMT-05:00 America/Chicago Chicago Chicago Time");
    EXPECT_EQ(msg(cls("NSTimeZone"), "timeZoneWithName:", text("Mars/Olympus_Mons")), nullptr);
    EXPECT_NE(msg(cls("NSTimeZone"), "timeZoneWithName:", text("US/Central")), nullptr) << "a link to America/Chicago";

    Id fixed = zone(-12600);
    EXPECT_EQ(fnd::utf8_of(msg(fixed, "name")), "GMT-0330");
    EXPECT_EQ(fnd::utf8_of(msg(fixed, "abbreviation")), "GMT-3:30");
    EXPECT_EQ(msg<std::int64_t>(fixed, "secondsFromGMT"), -12600);
    EXPECT_EQ(zone(19 * 3600), nullptr);
    EXPECT_NE(msg<signed char>(zone(3600), "isEqual:", zone(3600)), 0);
    EXPECT_EQ(msg<signed char>(zone(3600), "isEqual:", zone(7200)), 0);
}

// The calls Qt 5's Mac time zone backend makes; Studio aborted at the first one.
TEST_F(DarwinDates, ZonesAnswerWhatQtAsks) {
    msg<void>(cls("NSTimeZone"), "resetSystemTimeZone");
    Id names = msg(msg(cls("NSTimeZone"), "knownTimeZoneNames"), "objectEnumerator");
    bool chicago_listed = false, central_listed = false;
    for (Id name = msg(names, "nextObject"); name != nullptr; name = msg(names, "nextObject")) {
        chicago_listed |= fnd::utf8_of(name) == "America/Chicago";
        central_listed |= fnd::utf8_of(name) == "US/Central";
    }
    EXPECT_TRUE(chicago_listed);
    EXPECT_TRUE(central_listed) << "links are names too";

    Id chicago = msg(cls("NSTimeZone"), "timeZoneWithName:", text("America/Chicago"));
    ASSERT_NE(chicago, nullptr);
    EXPECT_EQ(msg<double>(chicago, "daylightSavingTimeOffsetForDate:", date(1689000000)), 3600) << "July";
    EXPECT_EQ(msg<double>(chicago, "daylightSavingTimeOffsetForDate:", date(kMoment)), 0) << "November";
    EXPECT_NE(msg<signed char>(chicago, "isDaylightSavingTimeForDate:", date(1689000000)), 0);
    EXPECT_EQ(msg<signed char>(chicago, "isDaylightSavingTimeForDate:", date(kMoment)), 0);

    Id next = msg(chicago, "nextDaylightSavingTimeTransitionAfterDate:", date(1689000000));
    ASSERT_NE(next, nullptr);
    EXPECT_EQ(unix_of(next), 1699167600) << "2023-11-05 07:00 UTC";
    Id first = msg(chicago, "nextDaylightSavingTimeTransitionAfterDate:", date(-std::numeric_limits<double>::max()));
    ASSERT_NE(first, nullptr);
    EXPECT_LT(unix_of(first), 0) << "the zone's first transition";
    EXPECT_EQ(msg(zone(3600), "nextDaylightSavingTimeTransitionAfterDate:", date(0)), nullptr);

    Id german = msg(msg(cls("NSLocale"), "alloc"), "initWithLocaleIdentifier:", text("de_DE"));
    EXPECT_EQ(fnd::utf8_of(msg(german, "localeIdentifier")), "de_DE");
    EXPECT_EQ(fnd::utf8_of(msg(chicago, "localizedName:locale:", std::int64_t{1}, german)), "CST");
    EXPECT_EQ(fnd::utf8_of(msg(chicago, "localizedName:locale:", std::int64_t{3}, german)), "CDT");
    objc::release(german);
}

TEST_F(DarwinDates, ParsesWhatItFormats) {
    Id d = parse("yyyy-MM-dd_HH:mm:ss.SSS", "2023-11-15_03:43:20.123");
    ASSERT_NE(d, nullptr);
    EXPECT_NEAR(unix_of(d), kMoment, 1e-6);
    d = parse("EEEE, MMMM d, y 'at' h:mm:ss a", "wednesday, November 15, 2023 at 3:43:20 am");
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(unix_of(d), 1700000000);
    d = parse("yyyyMMddHHmmss", "20231115034320");
    ASSERT_NE(d, nullptr) << "abutting numeric fields take their width";
    EXPECT_EQ(unix_of(d), 1700000000);
    for (const char* value : {"2023-11-14T22:13:20Z", "2023-11-15T03:43:20+05:30", "2023-11-14T16:13:20-0600"}) {
        d = parse("yyyy-MM-dd'T'HH:mm:ssXXX", value, zone(3600));
        ASSERT_NE(d, nullptr) << value;
        EXPECT_EQ(unix_of(d), 1700000000) << value;
    }
    d = parse("d MMM y HH:mm zzz", "9 Jul 2023 12:00 CDT",
              msg(cls("NSTimeZone"), "timeZoneWithName:", text("America/Chicago")));
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(unix_of(d), 1688922000);
}

TEST_F(DarwinDates, ParsingFillsInAndRejectsAsApplesDoes) {
    Id d = parse("HH:mm", "12:30", zone(0));
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(unix_of(d), 946729800) << "2000-01-01, Apple's default date";
    d = parse("yy-MM-dd", "99-12-31", zone(0));
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(unix_of(d), 946598400) << "1999";
    d = parse("yyyy-MM-dd HH:mm", "2023-03-12 03:30",
              msg(cls("NSTimeZone"), "timeZoneWithName:", text("America/Chicago")));
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(unix_of(d), 1678609800) << "after the spring-forward gap, CDT";
    for (const char* value : {"2023-02-29", "2023-13-01", "2023-11-15x", "2023-11", "", "2023/11/15"}) {
        EXPECT_EQ(parse("yyyy-MM-dd", value), nullptr) << value;
    }
    EXPECT_EQ(parse("HH:mm", "24:00"), nullptr);
    EXPECT_EQ(parse("h:mm a", "13:00 PM"), nullptr);
}

TEST_F(DarwinDates, StylesUseTheEnglishPatterns) {
    Id f = formatter("");
    msg<void>(f, "setDateStyle:", std::uint64_t{1});
    msg<void>(f, "setTimeStyle:", std::uint64_t{1});
    EXPECT_EQ(fnd::utf8_of(msg(f, "dateFormat")), "M/d/yy, h:mm a");
    EXPECT_EQ(fnd::utf8_of(msg(f, "stringFromDate:", date(kMoment))), "11/15/23, 3:43 AM");
    msg<void>(f, "setDateStyle:", std::uint64_t{4});
    msg<void>(f, "setTimeStyle:", std::uint64_t{0});
    EXPECT_EQ(fnd::utf8_of(msg(f, "stringFromDate:", date(kMoment))), "Wednesday, November 15, 2023");
    EXPECT_EQ(msg<std::uint64_t>(f, "dateStyle"), 4u);
    EXPECT_EQ(fnd::utf8_of(msg(make("NSDateFormatter"), "stringFromDate:", date(kMoment))), "") << "no format, no text";
    EXPECT_EQ(msg(f, "stringFromDate:", Id{nullptr}), nullptr);
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream out;
    out << in.rdbuf();
    return out.str();
}

TEST_F(DarwinDates, StringsWriteThemselvesToFiles) {
    char pattern[] = "/tmp/nightcap_string_write_XXXXXX";
    ASSERT_NE(mkdtemp(pattern), nullptr);
    const std::filesystem::path dir = pattern;
    constexpr std::uint64_t kUtf8 = 4, kAscii = 1, kUtf16 = 10;
    Id error = nullptr;
    const auto write = [&](Id string, const std::filesystem::path& path, bool atomically, std::uint64_t encoding) {
        error = nullptr;
        return msg<signed char>(string, "writeToFile:atomically:encoding:error:", text(path.string()),
                                static_cast<signed char>(atomically), encoding, &error) != 0;
    };

    EXPECT_TRUE(write(text("caf\xc3\xa9\n"), dir / "a.txt", true, kUtf8));
    EXPECT_EQ(error, nullptr);
    EXPECT_EQ(read_file(dir / "a.txt"), "caf\xc3\xa9\n");
    EXPECT_TRUE(write(text("x"), dir / "a.txt", false, kUtf8)) << "replaces the file";
    EXPECT_EQ(read_file(dir / "a.txt"), "x");
    EXPECT_TRUE(write(text("hi"), dir / "b.txt", false, kUtf16));
    EXPECT_EQ(read_file(dir / "b.txt"), std::string("\xff\xfeh\0i\0", 6));
    const mode_t mask = umask(0);
    umask(mask);
    struct stat written{};
    ASSERT_EQ(stat((dir / "a.txt").c_str(), &written), 0);
    EXPECT_EQ(written.st_mode & 0777, 0666 & ~mask) << "made as open(2) makes a file";

    EXPECT_FALSE(write(text("caf\xc3\xa9"), dir / "c.txt", true, kAscii));
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(msg<std::int64_t>(error, "code"), 517);
    EXPECT_FALSE(std::filesystem::exists(dir / "c.txt"));

    EXPECT_FALSE(write(text("x"), dir / "missing" / "d.txt", true, kUtf8));
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(fnd::utf8_of(msg(error, "domain")), "NSCocoaErrorDomain");
    EXPECT_EQ(msg<std::int64_t>(error, "code"), 4);
    Id underlying = msg(msg(error, "userInfo"), "objectForKey:", text("NSUnderlyingError"));
    ASSERT_NE(underlying, nullptr);
    EXPECT_EQ(msg<std::int64_t>(underlying, "code"), ENOENT);
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(dir), std::filesystem::directory_iterator()), 2)
        << "no temporary left";

    Id url = msg(cls("NSURL"), "fileURLWithPath:", text((dir / "e.txt").string()));
    EXPECT_NE(msg<signed char>(text("url"), "writeToURL:atomically:encoding:error:", url, static_cast<signed char>(1),
                               kUtf8, &error),
              0);
    EXPECT_EQ(read_file(dir / "e.txt"), "url");
    Id web = msg(cls("NSURL"), "URLWithString:", text("https://www.roblox.com/x"));
    EXPECT_EQ(msg<signed char>(text("url"), "writeToURL:atomically:encoding:error:", web, static_cast<signed char>(1),
                               kUtf8, &error),
              0);
    EXPECT_EQ(msg<std::int64_t>(error, "code"), 518);
    std::filesystem::remove_all(dir);
}

// Studio compares the identifiers with isEqualToData: before it saves over a file.
TEST_F(DarwinDates, VolumeIdentifiersCompareAsData) {
    const auto volume = [&](const char* path) {
        Id value = nullptr;
        msg<signed char>(msg(cls("NSURL"), "fileURLWithPath:", text(path)), "getResourceValue:forKey:error:", &value,
                         text("NSURLVolumeIdentifierKey"), static_cast<Id*>(nullptr));
        return value;
    };
    Id root = volume("/");
    Id proc = volume("/proc");
    ASSERT_NE(root, nullptr);
    ASSERT_NE(proc, nullptr);
    ASSERT_TRUE(fnd::is_kind(root, objc::class_named("NSData")));
    EXPECT_NE(msg<signed char>(root, "isEqualToData:", volume("/")), 0);
    EXPECT_EQ(msg<signed char>(root, "isEqualToData:", proc), 0);
    EXPECT_EQ(volume("/nightcap-missing"), nullptr);
}

TEST_F(DarwinDates, KeyConstantsHoldApplesValues) {
    const loader::HostLibrary foundation = make_foundation();
    const auto value = [&](const char* symbol) {
        const std::optional<std::uintptr_t> address = foundation.find(symbol);
        return address ? fnd::utf8_of(*reinterpret_cast<const Id*>(*address)) : std::string("<missing>");
    };
    EXPECT_EQ(value("_NSHTTPCookieName"), "Name");
    EXPECT_EQ(value("_NSHTTPCookieDomain"), "Domain");
    EXPECT_EQ(value("_NSLocalizedDescriptionKey"), "NSLocalizedDescription");
    EXPECT_EQ(value("_NSUnderlyingErrorKey"), "NSUnderlyingError");
    EXPECT_EQ(value("_NSRangeException"), "NSRangeException");
    EXPECT_EQ(value("_NSFilePosixPermissions"), "NSFilePosixPermissions");
    EXPECT_NE(foundation.find("_OBJC_CLASS_$_NSDateFormatter"), std::nullopt);

    // A cookie made with the constants, as the client makes its theme cookie.
    Id properties = fnd::dictionary_from(
        {{text(value("_NSHTTPCookieName")), text("RBXThemeOverride")},
         {text(value("_NSHTTPCookieValue")), text("dark")},
         {text(value("_NSHTTPCookieDomain")), text("www.roblox.com")},
         {text(value("_NSHTTPCookiePath")), text("/")}});
    EXPECT_NE(msg(cls("NSHTTPCookie"), "cookieWithProperties:", properties), nullptr);
}

// Studio passes some properties as numbers, as Apple's accepts.
TEST_F(DarwinDates, CookieTakesNumberProperties) {
    Id properties = fnd::dictionary_from(
        {{text("Name"), text(".ROBLOSECURITY")},
         {text("Value"), text("v")},
         {text("Domain"), text(".roblox.com")},
         {text("Version"), fnd::number_integer(0)},
         {text("Max-Age"), fnd::number_integer(3600)},
         {text("Secure"), fnd::number_bool(true)}});
    Id cookie = msg(cls("NSHTTPCookie"), "cookieWithProperties:", properties);
    ASSERT_NE(cookie, nullptr);
    EXPECT_NE(msg<signed char>(cookie, "isSecure"), 0);
    EXPECT_NE(msg(cookie, "expiresDate"), nullptr);
}

TEST_F(DarwinDates, CookieWithoutDomainTakesTheOriginHost) {
    Id origin = msg(cls("NSURL"), "URLWithString:", text("https://www.roblox.com/RobloxStudioAuth/userid"));
    Id expires = msg(cls("NSDate"), "dateWithTimeIntervalSinceNow:", 3600.0);
    Id properties = fnd::dictionary_from(
        {{text("OriginURL"), origin},
         {text("Path"), text("/RobloxStudioAuth/userid")},
         {text("Expires"), expires},
         {text("Name"), text("userid")},
         {text("Value"), text("v")}});
    Id cookie = msg(cls("NSHTTPCookie"), "cookieWithProperties:", properties);
    ASSERT_NE(cookie, nullptr) << "Studio saves its sign-in with these properties only";
    EXPECT_EQ(fnd::utf8_of(msg(cookie, "domain")), "www.roblox.com");
    EXPECT_EQ(msg<signed char>(cookie, "isSessionOnly"), 0);
}

TEST_F(DarwinDates, FileManagerTurnsPathBytesIntoAString) {
    Id manager = msg(cls("NSFileManager"), "defaultManager");
    const char bytes[] = "/tmp/session.AbC123trailing";
    Id path = msg(manager, "stringWithFileSystemRepresentation:length:", bytes, std::uint64_t{19});
    EXPECT_EQ(fnd::utf8_of(path), "/tmp/session.AbC123");
}

}  // namespace
}  // namespace nightcap::darwin
