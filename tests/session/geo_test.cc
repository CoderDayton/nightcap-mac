// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/geo.h"

#include <gtest/gtest.h>
#include <sys/stat.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#include "support/scratch.h"

namespace nightcap::session {
namespace {

constexpr std::int64_t kDay = 24 * 3600;

TEST(Geo, NamesThePlaceByCityAndCountry) {
    EXPECT_EQ(ParseIpInfoPlace(R"({"city":"Ashburn","region":"Virginia","country":"US"})"), "Ashburn, US");
    EXPECT_EQ(ParseIpInfoPlace(R"({"city":"","region":"Virginia","country":"US"})"), "Virginia, US");
    EXPECT_EQ(ParseIpInfoPlace(R"({"country":"DE"})"), "DE");
    EXPECT_EQ(ParseIpInfoPlace(R"({"city":"Ashburn"})"), "Ashburn");
    EXPECT_EQ(ParseIpInfoPlace(R"({"bogon":true,"city":"Ashburn","country":"US"})"), "");
    EXPECT_EQ(ParseIpInfoPlace(R"({"city":7,"country":"US"})"), "US");
    EXPECT_EQ(ParseIpInfoPlace(R"(["Ashburn"])"), "");
    EXPECT_EQ(ParseIpInfoPlace("not json"), "");
    EXPECT_EQ(ParseIpInfoPlace(R"({"city":"San Mateo","country":"US","org":"AS22697 Roblox"})"), "");
    EXPECT_EQ(ParseIpInfoPlace(R"({"city":"San Mateo","country":"US","org":"AS7922 Comcast"})"), "San Mateo, US");
}

TEST(Geo, ReadsTheCommunityServerListInItsPublishedForm) {
    const std::vector<ServerRange> ranges =
        ParseServerList(R"({"cdir":"128.116.0.0/17","city":"Sydney","country":"Australia"})"
                        R"({"cdir":"128.116.50.0/24","city":"Somewhere","country":"Nowhere"})"
                        R"({"cdir":"0.0.0.0/0","city":"Everywhere","country":"Japan"})"
                        R"({"cdir":"2001:db8::/32","city":"Six","country":"Japan"})"
                        R"({"cdir":"128.116.60.7/24","city":"","region":"Buenos Aires","country":"Argentina"})"
                        R"({"cdir":"128.116.70.0/24","city":"Line\nBreak {}","country":"Japan"})"
                        R"({ broken })");
    ASSERT_EQ(ranges.size(), 4U);
    EXPECT_EQ(FindServerPlace(ranges, *ParseEndpoint("128.116.33.33", 1)), "Sydney, AU");
    EXPECT_EQ(FindServerPlace(ranges, *ParseEndpoint("128.116.50.33", 1)), "Somewhere, Nowhere");
    EXPECT_EQ(FindServerPlace(ranges, *ParseEndpoint("128.116.60.33", 1)), "Buenos Aires, AR");
    EXPECT_EQ(FindServerPlace(ranges, *ParseEndpoint("128.116.70.33", 1)), "LineBreak {}, JP");
    EXPECT_EQ(FindServerPlace(ranges, *ParseEndpoint("128.116.200.1", 1)), "");
    EXPECT_EQ(FindServerPlace(ranges, *ParseEndpoint("2001:db8::1", 1)), "");
    const std::vector<ServerRange> array =
        ParseServerList(R"([{"cidr":"10.1.0.0/16","city":"Tokyo","country":"Japan"}])");
    ASSERT_EQ(array.size(), 1U);
    EXPECT_EQ(FindServerPlace(array, *ParseEndpoint("10.1.2.3", 1)), "Tokyo, JP");
}

TEST(Geo, ServerListDownloadsWeeklyAndKeepsTheLastCopy) {
    test_support::ScratchDir scratch;
    const std::filesystem::path file = scratch.path() / "cache/nightcap/server-locations.json";
    const Endpoint server = *ParseEndpoint("128.116.2.33", 1);
    const std::atomic<bool> cancel{false};
    int fetches = 0;
    std::string city = "Ashburn";
    bool online = true;
    const GeoFetch fetch = [&](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
        ++fetches;
        EXPECT_EQ(url, kCommunityServerList.url);
        if (!online) return fail("offline");
        return R"({"cdir":"128.116.2.0/24","city":")" + city + R"(","country":"United States"})";
    };

    ServerLocationList list(kCommunityServerList, file);
    EXPECT_EQ(list.Find(server, 1000, fetch, cancel), "Ashburn, US");
    EXPECT_EQ(list.Find(server, 1000 + 6 * kDay, fetch, cancel), "Ashburn, US");
    EXPECT_EQ(fetches, 1);

    online = false;
    ServerLocationList reread(kCommunityServerList, file);
    EXPECT_EQ(reread.Find(server, 1000 + kDay, fetch, cancel), "Ashburn, US");
    EXPECT_EQ(fetches, 1);
    EXPECT_EQ(reread.Find(server, 1000 + 8 * kDay, fetch, cancel), "Ashburn, US");
    EXPECT_EQ(reread.Find(server, 1000 + 8 * kDay + 60, fetch, cancel), "Ashburn, US");
    EXPECT_EQ(fetches, 2);

    online = true;
    city = "Dallas";
    EXPECT_EQ(reread.Find(server, 1000 + 8 * kDay + 3600, fetch, cancel), "Dallas, US");
    EXPECT_EQ(fetches, 3);
    ServerLocationList offline_start(kCommunityServerList);
    online = false;
    EXPECT_EQ(offline_start.Find(server, 1000, fetch, cancel), "");
}

TEST(Geo, NightcapListDownloadsDaily) {
    const Endpoint server = *ParseEndpoint("128.116.33.33", 1);
    const std::atomic<bool> cancel{false};
    int fetches = 0;
    const GeoFetch fetch = [&](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
        ++fetches;
        EXPECT_EQ(url, kNightcapServerList.url);
        return std::string(R"([{"cidr":"128.116.33.0/24","city":"Manila","country":"Philippines","pop":"mnl1"}])");
    };
    ServerLocationList list(kNightcapServerList);
    EXPECT_EQ(list.Find(server, 1000, fetch, cancel), "Manila, PH");
    EXPECT_EQ(list.Find(server, 1000 + 23 * 3600, fetch, cancel), "Manila, PH");
    EXPECT_EQ(fetches, 1);
    EXPECT_EQ(list.Find(server, 1000 + kDay, fetch, cancel), "Manila, PH");
    EXPECT_EQ(fetches, 2);
}

TEST(Geo, ABlockWithoutStunPointsToASameCityBlockWithIt) {
    test_support::ScratchDir scratch;
    const std::filesystem::path file = scratch.path() / "cache/nightcap/nightcap-server-locations.json";
    const Endpoint ashburn = *ParseEndpoint("128.116.56.33", 1);
    const std::atomic<bool> cancel{false};
    int fetches = 0;
    const GeoFetch fetch = [&](const std::string&, const std::atomic<bool>&) -> Result<std::string> {
        ++fetches;
        return std::string(R"([{"cidr":"128.116.56.0/24","city":"Ashburn","country":"United States"},)"
                           R"({"cidr":"128.116.53.0/24","city":"Ashburn","country":"United States","pop":"iad"},)"
                           R"({"cidr":"128.116.102.0/24","city":"Miami","country":"United States"}])");
    };
    ServerLocationList list(kNightcapServerList, file);
    EXPECT_EQ(list.Find(ashburn, 1000, fetch, cancel), "Ashburn, US");
    ASSERT_TRUE(list.StunBlockFor(ashburn));
    EXPECT_EQ(list.StunBlockFor(ashburn)->AddressText(), "128.116.53.0");
    EXPECT_EQ(list.StunBlockFor(*ParseEndpoint("128.116.53.33", 1)), std::nullopt);
    EXPECT_EQ(list.StunBlockFor(*ParseEndpoint("128.116.102.33", 1)), std::nullopt);
    EXPECT_EQ(list.StunBlockFor(*ParseEndpoint("8.8.8.8", 1)), std::nullopt);

    ServerLocationList reread(kNightcapServerList, file);
    EXPECT_EQ(reread.Find(ashburn, 1000 + 3600, fetch, cancel), "Ashburn, US");
    EXPECT_EQ(fetches, 1);
    ASSERT_TRUE(reread.StunBlockFor(ashburn));
    EXPECT_EQ(reread.StunBlockFor(ashburn)->AddressText(), "128.116.53.0");

    // A copy cached before the flags existed is fetched again, not used for a day without them.
    test_support::WriteFile(file, R"({"fetched":1000,"ranges":[["128.116.56.0/24","Ashburn, US"]]})");
    ServerLocationList old(kNightcapServerList, file);
    EXPECT_EQ(old.Find(ashburn, 1000 + 3600, fetch, cancel), "Ashburn, US");
    EXPECT_EQ(fetches, 2);
    EXPECT_TRUE(old.StunBlockFor(ashburn));
}

TEST(Geo, CapsAndCleansRemoteText) {
    EXPECT_EQ(SanitizePlace("Ash\nburn\x1b[31m"), "Ashburn[31m");
    EXPECT_EQ(SanitizePlace("\xe2\x80\xae"
                            "evil\xe2\x80\x8b"),
              "evil");
    EXPECT_EQ(SanitizePlace("caf\xc3\xa9 \xff ok"), "caf\xc3\xa9  ok");
    EXPECT_EQ(SanitizePlace("  padded  "), "padded");
    const std::string long_city(100, 'a');
    const std::string capped = SanitizePlace(long_city);
    EXPECT_EQ(capped, std::string(kLongestPlace - 1, 'a') + "…");
    const std::string place = ParseIpInfoPlace(R"({"city":")" + long_city + R"(","country":"US"})");
    EXPECT_EQ(place.substr(place.size() - 4), ", US");
    EXPECT_LE(place.size(), kLongestPlace + 2);
    std::string accents;
    for (int i = 0; i < 60; ++i) accents += "\xc3\xa9";
    EXPECT_EQ(SanitizePlace(accents).size(), (kLongestPlace - 1) * 2 + 3);
}

TEST(Geo, KeysTheCacheByNetwork) {
    EXPECT_EQ(GeoKey(*ParseEndpoint("128.116.2.33", 1)), "128.116.2.0/24");
    EXPECT_EQ(GeoKey(*ParseEndpoint("2001:db8:85a3:1:2::7", 1)), "2001:db8:85a3::/48");
    EXPECT_EQ(IpInfoUrl(*ParseEndpoint("128.116.2.33", 1)), "https://ipinfo.io/128.116.2.33/json");
}

TEST(Geo, CacheKeepsPlacesForAWeekOnDisk) {
    test_support::ScratchDir scratch;
    const std::filesystem::path file = scratch.path() / "cache/nightcap/geo.json";
    GeoCache cache(file);
    cache.Load(1000);
    ASSERT_TRUE(cache.Store("128.116.2.0/24", "Ashburn, US", 1000));
    struct stat info{};
    ASSERT_EQ(::stat(file.c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777, 0600U);

    GeoCache reread(file);
    reread.Load(1000 + 6 * kDay);
    EXPECT_EQ(reread.Find("128.116.2.0/24", 1000 + 6 * kDay), "Ashburn, US");
    EXPECT_EQ(reread.Find("128.116.2.0/24", 1000 + 8 * kDay), std::nullopt);
    GeoCache stale(file);
    stale.Load(1000 + 8 * kDay);
    EXPECT_EQ(stale.size(), 0U);
}

TEST(Geo, CacheIgnoresABrokenOrHostileFile) {
    test_support::ScratchDir scratch;
    const std::filesystem::path file = scratch.path() / "geo.json";
    test_support::WriteFile(file, "{broken");
    GeoCache broken(file);
    broken.Load(1000);
    EXPECT_EQ(broken.size(), 0U);
    test_support::WriteFile(file, R"({"version":1,"places":{"a/24":{"place":"X\u0007Y","at":999},)"
                                  R"("b/24":{"place":"","at":999},"c/24":{"place":"Z","at":5000}}})");
    GeoCache hostile(file);
    hostile.Load(1000);
    EXPECT_EQ(hostile.Find("a/24", 1000), "XY");
    EXPECT_EQ(hostile.Find("b/24", 1000), std::nullopt);
    EXPECT_EQ(hostile.Find("c/24", 1000), std::nullopt);
}

TEST(Geo, CacheHoldsABoundedNumberOfPlaces) {
    GeoCache cache;
    for (std::size_t i = 0; i < GeoCache::kMaximumEntries + 10; ++i) {
        ASSERT_TRUE(cache.Store("net" + std::to_string(i), "P", static_cast<std::int64_t>(1000 + i)));
    }
    EXPECT_EQ(cache.size(), GeoCache::kMaximumEntries);
    EXPECT_EQ(cache.Find("net0", 2000), std::nullopt);
    EXPECT_TRUE(cache.Find("net" + std::to_string(GeoCache::kMaximumEntries + 9), 2000));
}

class Results {
public:
    void Add(const GeoResult& result) {
        const std::lock_guard guard(lock_);
        results_.push_back(result);
        changed_.notify_all();
    }
    std::vector<GeoResult> WaitFor(std::size_t count) {
        std::unique_lock guard(lock_);
        changed_.wait_for(guard, std::chrono::seconds(5), [&] { return results_.size() >= count; });
        return results_;
    }

private:
    std::mutex lock_;
    std::condition_variable changed_;
    std::vector<GeoResult> results_;
};

TEST(GeoLookup, LooksUpOnceAndAnswersRepeatsFromTheCache) {
    test_support::ScratchDir scratch;
    Results results;
    std::atomic<int> fetches{0};
    GeoLookup lookup(
        [&](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
            if (url == kNightcapServerList.url || url == kCommunityServerList.url) return fail("offline");
            ++fetches;
            EXPECT_EQ(url, "https://ipinfo.io/128.116.2.33/json");
            return std::string(R"({"city":"Ashburn","country":"US"})");
        },
        scratch.path() / "geo.json", [&](const GeoResult& result) { results.Add(result); }, [] { return 1000; });
    lookup.Request(1, *ParseEndpoint("128.116.2.33", 5));
    ASSERT_EQ(results.WaitFor(1).size(), 1U);
    lookup.Request(2, *ParseEndpoint("128.116.2.200", 5));
    const std::vector<GeoResult> got = results.WaitFor(2);
    ASSERT_EQ(got.size(), 2U);
    EXPECT_EQ(got[0].place, "Ashburn, US");
    EXPECT_EQ(got[1].generation, 2U);
    EXPECT_EQ(DescribePlace(got[0]), "  [server-info] server=128.116.2.x source=ipinfo location=Ashburn, US");
    EXPECT_EQ(DescribePlace(got[1]), DescribePlace(got[0])) << "a rejoin answered from the cache logs the same";
    EXPECT_EQ(fetches, 1);
}

TEST(GeoLookup, ANewerJoinCancelsTheOlderLookup) {
    Results results;
    std::atomic<bool> first_started{false};
    GeoLookup lookup(
        [&](const std::string& url, const std::atomic<bool>& cancel) -> Result<std::string> {
            if (url.find("10.0.0.1") != std::string::npos) {
                first_started = true;
                while (!cancel) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                return fail("cancelled");
            }
            return std::string(R"({"city":"Paris","country":"FR"})");
        },
        {}, [&](const GeoResult& result) { results.Add(result); });
    lookup.Request(1, *ParseEndpoint("10.0.0.1", 5));
    while (!first_started) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    lookup.Request(2, *ParseEndpoint("10.0.1.1", 5));
    const std::vector<GeoResult> got = results.WaitFor(1);
    ASSERT_EQ(got.size(), 1U);
    EXPECT_EQ(got[0].generation, 2U);
    EXPECT_EQ(got[0].place, "Paris, FR");
}

TEST(GeoLookup, LooksUpTheNextGameAfterALeaveDroppedTwice) {
    Results results;
    GeoLookup lookup(
        [](const std::string&, const std::atomic<bool>&) -> Result<std::string> {
            return std::string(R"({"city":"London","country":"GB"})");
        },
        {}, [&](const GeoResult& result) { results.Add(result); });
    lookup.Request(1, *ParseEndpoint("128.116.2.33", 5));
    ASSERT_EQ(results.WaitFor(1).size(), 1U);
    lookup.Drop();
    lookup.Drop();
    lookup.Request(2, *ParseEndpoint("128.116.30.33", 5));
    const std::vector<GeoResult> got = results.WaitFor(2);
    ASSERT_EQ(got.size(), 2U);
    EXPECT_EQ(got[1].generation, 2U);
    EXPECT_EQ(got[1].place, "London, GB");
}

TEST(GeoLookup, AsksNightcapsListThenTheCommunityListThenIpInfo) {
    test_support::ScratchDir scratch;
    Results results;
    std::vector<std::string> urls;
    std::mutex urls_lock;
    GeoLookup lookup(
        [&](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
            const std::lock_guard guard(urls_lock);
            urls.push_back(url);
            if (url == kNightcapServerList.url) {
                return std::string(R"([{"cidr":"128.116.33.0/24","city":"Manila","country":"Philippines"}])");
            }
            if (url == kCommunityServerList.url) {
                return std::string(R"({"cdir":"128.116.33.0/24","city":"Elsewhere","country":"Japan"})"
                                   R"({"cdir":"128.116.50.0/24","city":"Tokyo","country":"Japan"})");
            }
            return std::string(R"({"city":"San Mateo","country":"US","org":"AS22697 Roblox"})");
        },
        scratch.path() / "geo.json", [&](const GeoResult& result) { results.Add(result); }, [] { return 1000; });
    lookup.Request(1, *ParseEndpoint("128.116.33.33", 5));
    ASSERT_EQ(results.WaitFor(1).size(), 1U);
    lookup.Request(2, *ParseEndpoint("128.116.50.33", 5));
    ASSERT_EQ(results.WaitFor(2).size(), 2U);
    lookup.Request(3, *ParseEndpoint("128.116.114.33", 5));
    const std::vector<GeoResult> got = results.WaitFor(3);
    ASSERT_EQ(got.size(), 3U);
    EXPECT_EQ(DescribePlace(got[0]), "  [server-info] server=128.116.33.x source=nightcap location=Manila, PH");
    EXPECT_EQ(DescribePlace(got[1]), "  [server-info] server=128.116.50.x source=community location=Tokyo, JP");
    EXPECT_EQ(DescribePlace(got[2]),
              "  [server-info] server=128.116.114.x source=none location=unknown (no place in the reply)");
    const std::lock_guard guard(urls_lock);
    EXPECT_EQ(urls, (std::vector<std::string>{
                        std::string(kNightcapServerList.url), std::string(kCommunityServerList.url),
                        "https://ipinfo.io/128.116.114.33/json"}));
}

TEST(GeoLookup, ReportsWhyALookupFailed) {
    Results results;
    GeoLookup lookup(
        [](const std::string&, const std::atomic<bool>&) -> Result<std::string> { return fail("HTTP 429"); }, {},
        [&](const GeoResult& result) { results.Add(result); });
    lookup.Request(1, *ParseEndpoint("10.0.0.1", 5));
    const std::vector<GeoResult> got = results.WaitFor(1);
    ASSERT_EQ(got.size(), 1U);
    EXPECT_TRUE(got[0].place.empty());
    EXPECT_EQ(got[0].error, "HTTP 429");
}

}
}
