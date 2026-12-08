// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>

#include "nightcap/config/fflags.h"
#include "nightcap/settings/fflags/catalogue.h"
#include "nightcap/settings/fflags/preset.h"
#include "nightcap/settings/fflags/search.h"

namespace nightcap::settings {
namespace {

TEST(FlagCatalogueTest, EntriesAreWellFormed) {
    std::set<std::string_view> names;
    std::set<FlagGroup> groups;
    for (const FlagGroupInfo& group : FlagGroups()) groups.insert(group.id);
    for (const CatalogFlag& flag : FlagCatalogue()) {
        EXPECT_TRUE(groups.contains(flag.group)) << flag.name();
        EXPECT_FALSE(flag.summary.empty()) << flag.name();
        EXPECT_FALSE(flag.effects.empty()) << flag.name();
        for (std::string_view name : flag.names) {
            EXPECT_TRUE(names.insert(name).second) << name;
            EXPECT_FALSE(IsRemovedFlag(name)) << name;
            EXPECT_EQ(FindCatalogFlag(name), &flag);
        }
        EXPECT_NE(flag.levels.empty(), !flag.number.has_value()) << flag.name();
        for (const FlagLevel& level : flag.levels) {
            EXPECT_EQ(level.values.size(), flag.names.size()) << flag.name();
            for (std::string_view value : level.values) EXPECT_TRUE(ParseFlagValue(value)) << value;
        }
        if (!flag.levels.empty()) {
            EXPECT_LT(flag.default_level, flag.levels.size()) << flag.name();
        }
        if (flag.number) {
            EXPECT_LE(flag.number->minimum, flag.number->fallback);
            EXPECT_LE(flag.number->fallback, flag.number->maximum);
            EXPECT_GT(flag.number->step, 0);
            for (const FlagEffect& effect : flag.effects) {
                EXPECT_TRUE(effect.text.starts_with("Lower: ") || effect.text.starts_with("Higher: ")) << effect.text;
            }
        }
    }
    EXPECT_EQ(FlagCatalogue().size(), 12U);
}

TEST(FlagCatalogueTest, EveryLevelIsWhatNightcapLoads) {
    for (const CatalogFlag& flag : FlagCatalogue()) {
        for (const FlagLevel& level : flag.levels) {
            Preset preset{"p", {}};
            for (std::size_t i = 0; i < flag.names.size(); ++i) {
                preset.flags.push_back({std::string(flag.names[i]), *ParseFlagValue(level.values[i]), true});
            }
            const auto loaded = config::ValidateFflags(FFlagsText(preset));
            ASSERT_TRUE(loaded.has_value()) << flag.name();
            EXPECT_EQ(loaded->size(), flag.names.size());
        }
    }
}

TEST(FlagCatalogueTest, MsaaOffIsOneSample) {
    const CatalogFlag* msaa = FindCatalogFlag("FIntDebugForceMSAASamples");
    ASSERT_NE(msaa, nullptr);
    ASSERT_FALSE(msaa->levels.empty());
    EXPECT_EQ(msaa->levels.front().label, "Off");
    EXPECT_EQ(msaa->levels.front().values.front(), "1");
}

TEST(FlagValueTest, ValuesCompareAsRobloxReadsThem) {
    EXPECT_TRUE(SameFlagValue(std::string("True"), true));
    EXPECT_TRUE(SameFlagValue(std::string("0"), std::int64_t{0}));
    EXPECT_TRUE(SameFlagValue(std::string("007"), std::int64_t{7}));
    EXPECT_FALSE(SameFlagValue(std::string("yes"), true));
    EXPECT_FALSE(SameFlagValue(std::string("1234567890123456789"), std::int64_t{0}));
    EXPECT_EQ(ParseFlagValue("1.5"), std::nullopt);
    EXPECT_EQ(ParseFlagValue("null"), std::nullopt);
    EXPECT_EQ(ParseFlagValue("\"x\""), FlagValue(std::string("x")));
    EXPECT_EQ(FlagValueJson(std::string("a\"b")), "\"a\\\"b\"");
}

TEST(FlagValueTest, RemovedFlagsAreKnown) {
    EXPECT_TRUE(IsRemovedFlag("FFlagDebugDisableTelemetryV2"));
    EXPECT_TRUE(IsRemovedFlag("FIntRuntimeMaxNumOfThreads"));
    EXPECT_FALSE(IsRemovedFlag("FFlagDebugSkyGray"));
}

Preset Sample() {
    return {
        "p",
        {{"DFFlagTextureQualityOverrideEnabled", std::string("True"), true},
         {"DFIntTextureQualityOverride", std::int64_t{2}, true},
         {"FFlagAdServiceEnabled", false, true},
         {"MyOwnFlag", std::string("x"), false}}};
}

TEST(FlagRowsTest, FlagsSetTogetherAreOneRowNamedAfterTheFirst) {
    const std::vector<FlagRow> rows = PresetRows(Sample());
    ASSERT_EQ(rows.size(), 3U);
    EXPECT_EQ(rows[0].name, "DFIntTextureQualityOverride");
    EXPECT_EQ(rows[0].names.size(), 2U);
    EXPECT_EQ(rows[0].level, 2U);
    EXPECT_TRUE(rows[1].removed);
    EXPECT_EQ(rows[2].catalog, nullptr);
    EXPECT_FALSE(rows[2].on);
}

TEST(FlagRowsTest, AMemberWithoutItsFirstNameIsARowOfItsOwn) {
    const Preset preset{"p", {{"DFFlagTextureQualityOverrideEnabled", true, true}}};
    const std::vector<FlagRow> rows = PresetRows(preset);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0].catalog, nullptr);
}

TEST(FlagTextTest, OnlyOnFlagsGoToFFlagsInPresetOrder) {
    EXPECT_EQ(FFlagsText(Sample()),
              "{\n  \"DFFlagTextureQualityOverrideEnabled\": \"True\",\n  \"DFIntTextureQualityOverride\": 2,\n"
              "  \"FFlagAdServiceEnabled\": false\n}\n");
    EXPECT_EQ(FFlagsText(Preset{"e", {}}), "{\n}\n");
}

TEST(PresetNameTest, NewNamesAreUniqueIgnoringCase) {
    PresetState state{"My setup", {{"My setup", {}}, {"my SETUP 2", {}}}};
    EXPECT_EQ(UniquePresetName(state, "My setup"), "My setup 3");
    EXPECT_EQ(UniquePresetName(state, "Other"), "Other");
    EXPECT_NE(state.Find("MY SETUP"), nullptr);
}

TEST(FlagSearchTest, SearchRanksNamesOverTextAndFiltersByGroup) {
    const std::vector<SearchHit> sky = SearchFlags("sky", std::nullopt, nullptr);
    ASSERT_FALSE(sky.empty());
    EXPECT_EQ(sky.front().name, "FFlagDebugSkyGray");
    for (const SearchHit& hit : SearchFlags("", FlagGroup::kLookAndFeel, nullptr)) {
        EXPECT_EQ(hit.catalog->group, FlagGroup::kLookAndFeel);
    }
    EXPECT_FALSE(SearchFlags("MEMORY", std::nullopt, nullptr).empty());
    EXPECT_TRUE(SearchFlags("zzzz", std::nullopt, nullptr).empty());
    const Preset preset = Sample();
    const std::vector<SearchHit> own = SearchFlags("myown", std::nullopt, &preset);
    ASSERT_EQ(own.size(), 1U);
    EXPECT_TRUE(own.front().in_preset);
}

TEST(FlagSearchTest, SearchIsCheapWithTwoThousandFlags) {
    Preset preset{"big", {}};
    for (int i = 0; i < 2000; ++i) preset.flags.push_back({"FIntUserFlagNumber" + std::to_string(i), true, true});
    std::vector<double> times;
    for (const char* query : {"f", "fi", "fin", "user", "number1", "9", "memory", "zzz", "fps", "grass"}) {
        const auto start = std::chrono::steady_clock::now();
        const auto hits = SearchFlags(query, std::nullopt, &preset);
        times.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
    }
    std::ranges::sort(times);
    RecordProperty("search_median_us", std::to_string(times[times.size() / 2]));
    std::printf("[measure] search with 2000 flags: median %.0f us, max %.0f us\n", times[times.size() / 2],
                times.back());
    EXPECT_LT(times[times.size() / 2], 20000.0);
}

}
}
