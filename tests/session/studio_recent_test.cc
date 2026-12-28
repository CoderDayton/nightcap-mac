// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/studio_experiences.h"
#include "nightcap/session/studio_recent.h"

#include <gtest/gtest.h>

#include "support/plist.h"

namespace nightcap::session {
namespace {

using Date = test_support::PlistDate;

constexpr std::int64_t kEpoch = 978307200;

std::string Recents() {
    return test_support::BinaryPlist({
        // Studio's two keys for a published place don't spell the entry the same way past its number.
        {"rbxRecentRobloxApiGames_v02_7.d0gameId", std::string("383310974")},
        {"rbxRecentRobloxApiGames_v02_7.d0elastReadTime", Date{150}},
        {"rbxRecentRobloxApiGames_v02_7.d1gameId", std::string("12x")},
        {"rbxRecentRobloxApiGames_v02_7.rbxRecentRobloxApiGamesCount", std::int64_t{2}},
        {"7rbxRecentFiles_v03.0name", std::string("/Users/someone/Home/Desktop/obby.rbxl")},
        {"7rbxRecentFiles_v03.0lastReadTime", Date{100}},
        {"7rbxRecentFiles_v03.1name", std::u16string(u"/Users/someone/Home/caf\u00e9 \U0001F3AE.rbxlx")},
        {"7rbxRecentFiles_v03.1lastReadTime", Date{200}},
        {"7rbxRecentFiles_v03.rbxRecentFilesCount", std::int64_t{2}},
        {"9rbxRecentFiles_v03.0name", std::string("/Users/someone/Home/Desktop/obby.rbxl")},
        {"9rbxRecentFiles_v03.0lastReadTime", Date{300}},
        {"unrelated.name", std::string("nothing")},
    });
}

TEST(StudioRecentTest, ListsEveryAccountsFilesNewestFirstOnce) {
    const std::vector<StudioFile> files = ParseStudioFiles(Recents());

    ASSERT_EQ(files.size(), 2U);
    EXPECT_EQ(files[0].path, "/Users/someone/Home/Desktop/obby.rbxl");
    EXPECT_EQ(files[0].opened, kEpoch + 300);
    EXPECT_EQ(files[1].path, "/Users/someone/Home/caf\u00e9 \U0001F3AE.rbxlx");
}

TEST(StudioRecentTest, ListsThePublishedPlaces) {
    const std::vector<StudioGame> games = ParseStudioGames(Recents());

    ASSERT_EQ(games.size(), 1U);
    EXPECT_EQ(games[0].universe, 383310974);
    EXPECT_EQ(games[0].opened, kEpoch + 150);
}

TEST(StudioRecentTest, ReadsDamagedDataWithoutFailing) {
    const std::string whole = Recents();
    for (std::size_t length = 0; length < whole.size(); ++length)
        EXPECT_TRUE(ParseStudioFiles(std::string_view(whole).substr(0, length)).empty()) << length;
    for (std::size_t at = 8; at < whole.size(); ++at) {
        std::string damaged = whole;
        damaged[at] = static_cast<char>(0xFF);
        EXPECT_LE(ParseStudioFiles(damaged).size(), 3U) << at;
    }
    EXPECT_TRUE(ParseStudioFiles("<?xml version=\"1.0\"?><plist/>").empty());
}

TEST(StudioExperiencesTest, AsksForTheUserOrAGroup) {
    EXPECT_EQ(StudioExperiencesUrl(0), "https://develop.roblox.com/v1/user/universes?limit=100&sortOrder=Desc");
    EXPECT_EQ(StudioExperiencesUrl(7), "https://develop.roblox.com/v1/groups/7/universes?limit=100&sortOrder=Desc");
}

TEST(StudioExperiencesTest, ReadsTheListsMostRecentlyUpdatedFirst) {
    const auto groups = ParseStudioGroups(R"({"data":[{"id":7,"name":"Makers"},{"name":"nameless"},3]})");
    ASSERT_TRUE(groups.has_value());
    ASSERT_EQ(groups->size(), 1U);
    EXPECT_EQ(groups->front().name, "Makers");

    const auto experiences = ParseStudioExperiences(R"({"data":[
        {"id":5,"name":"Old","rootPlaceId":50,"privacyType":"Public","updated":"2025-01-02T03:04:05.1234567Z"},
        {"id":6,"name":"New","rootPlaceId":null,"privacyType":"Private","updated":"2026-05-06T07:08:09Z"}]})");
    ASSERT_TRUE(experiences.has_value());
    ASSERT_EQ(experiences->size(), 2U);
    EXPECT_EQ((*experiences)[0].name, "New");
    EXPECT_FALSE((*experiences)[0].is_public);
    EXPECT_EQ((*experiences)[0].root_place, 0);
    EXPECT_TRUE((*experiences)[1].is_public);
    EXPECT_EQ((*experiences)[1].root_place, 50);

    EXPECT_FALSE(ParseStudioExperiences(R"({"errors":[{"message":"no"}]})").has_value());
    EXPECT_FALSE(ParseStudioGroups("not json").has_value());
}

TEST(StudioExperiencesTest, AsksForNumbersOnPublicExperiencesOnly) {
    std::vector<Experience> experiences(2);
    experiences[0].universe = 1;
    experiences[0].is_public = true;
    experiences[1].universe = 2;
    std::vector<std::string> asked;
    const FetchText fetch = [&asked](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
        asked.push_back(url);
        if (url.contains("votes")) return std::string(R"({"data":[{"id":1,"upVotes":9,"downVotes":1}]})");
        return std::string(R"({"data":[{"id":1,"playing":3,"visits":40,"favoritedCount":5,"maxPlayers":8,
            "genre_l1":"RPG"},{"id":2,"playing":99}]})");
    };
    const std::atomic<bool> cancel{false};

    LookUpStats(experiences, fetch, cancel);

    ASSERT_EQ(asked.size(), 2U);
    EXPECT_EQ(asked[0], "https://games.roblox.com/v1/games?universeIds=1");
    ASSERT_TRUE(experiences[0].stats.has_value());
    EXPECT_EQ(experiences[0].stats->playing, 3);
    EXPECT_EQ(experiences[0].stats->server_size, 8);
    EXPECT_EQ(experiences[0].stats->up_votes, 9);
    EXPECT_EQ(experiences[0].stats->genre, "RPG");
    EXPECT_FALSE(experiences[1].stats.has_value());
    EXPECT_EQ(StudioUniversesUrl({4, 5}), "https://develop.roblox.com/v1/universes/multiget?ids=4&ids=5");
}

TEST(StudioExperiencesTest, LooksPicturesUpFiftyAtATime) {
    std::vector<Experience> experiences(51);
    for (std::size_t i = 0; i < experiences.size(); ++i) experiences[i].universe = static_cast<std::int64_t>(i + 1);
    std::vector<std::string> asked;
    const FetchText fetch = [&asked](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
        asked.push_back(url);
        return std::string(R"({"data":[
            {"universeId":1,"thumbnails":[{"state":"Completed","imageUrl":"https://tr.rbxcdn.com/a"}]},
            {"universeId":2,"thumbnails":[]},
            {"universeId":51,"thumbnails":[{"state":"Pending","imageUrl":""}]}]})");
    };
    const std::atomic<bool> cancel{false};

    LookUpPictures(experiences, fetch, cancel);

    ASSERT_EQ(asked.size(), 2U);
    EXPECT_NE(asked[1].find("universeIds=51&"), std::string::npos);
    EXPECT_EQ(experiences[0].picture_url, "https://tr.rbxcdn.com/a");
    EXPECT_TRUE(experiences[1].picture_url.empty());
    EXPECT_TRUE(experiences[50].picture_url.empty());
}

}
}
