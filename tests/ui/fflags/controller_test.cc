// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QSignalSpy>

#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

using test_support::ReadFile;
using test_support::WriteFile;

class FFlagsControllerTest : public BridgeTest {
protected:
    FFlagsController& Load() {
        FFlagsController& flags = *Start().fflags();
        flags.load();
        EXPECT_TRUE(WaitFor([&] { return flags.ready() && !flags.busy(); }));
        return flags;
    }

    QVariant Field(FFlagsController& flags, const QString& key, const QString& role) {
        const int row = flags.flags()->Find("key", key);
        return row < 0 ? QVariant() : flags.flags()->value(row, role);
    }

    std::string Saved() const { return ReadFile(config_root() / "fflags.json"); }

    const QString sky_ = QStringLiteral("FFlagDebugSkyGray");
    const QString msaa_ = QStringLiteral("FIntDebugForceMSAASamples");
};

TEST_F(FFlagsControllerTest, TheListHoldsEveryCatalogueFlagAndStagesEditsUntilSaved) {
    FFlagsController& flags = Load();
    EXPECT_EQ(flags.flags()->count(), static_cast<int>(settings::FlagCatalogue().size()));
    EXPECT_EQ(flags.preset(), QStringLiteral("My setup"));
    EXPECT_FALSE(flags.dirty());
    EXPECT_EQ(Field(flags, sky_, QStringLiteral("kind")).toString(), QStringLiteral("toggle"));
    EXPECT_EQ(Field(flags, msaa_, QStringLiteral("kind")).toString(), QStringLiteral("levels"));
    const QVariantList levels = Field(flags, msaa_, QStringLiteral("levels")).toList();
    ASSERT_EQ(levels.size(), 4);
    EXPECT_EQ(levels.front().toMap().value(QStringLiteral("value")).toString(), QStringLiteral("0"));
    EXPECT_EQ(levels.back().toMap().value(QStringLiteral("value")).toString(), QStringLiteral("-1"));
    EXPECT_EQ(levels.back().toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Nightcap default"));
    EXPECT_FALSE(flags.ownShown());
    EXPECT_FALSE(flags.narrowed());
    EXPECT_EQ(flags.presetChoices().size(), flags.presets().size());
    EXPECT_EQ(Field(flags, msaa_, QStringLiteral("level")).toInt(), -1);

    QSignalSpy rows(flags.flags(), &QAbstractItemModel::dataChanged);
    QSignalSpy resets(flags.flags(), &QAbstractItemModel::modelReset);
    ASSERT_TRUE(flags.setOn(sky_, true));
    ASSERT_TRUE(flags.setLevel(msaa_, 2));
    EXPECT_EQ(rows.count(), 2);
    EXPECT_EQ(resets.count(), 0);
    EXPECT_TRUE(Field(flags, sky_, QStringLiteral("on")).toBool());
    EXPECT_TRUE(Field(flags, sky_, QStringLiteral("changed")).toBool());
    EXPECT_EQ(Field(flags, msaa_, QStringLiteral("level")).toInt(), 2);
    EXPECT_TRUE(flags.dirty());
    EXPECT_EQ(flags.summary(), QStringLiteral("2 unsaved changes in “My setup”"));
    EXPECT_FALSE(std::filesystem::exists(config_root() / "fflags.json"));

    QSignalSpy saved(&flags, &FFlagsController::saved);
    flags.save();
    EXPECT_TRUE(flags.busy());
    ASSERT_TRUE(WaitFor([&] { return saved.count() == 1; }));
    EXPECT_FALSE(flags.dirty());
    EXPECT_FALSE(Field(flags, sky_, QStringLiteral("changed")).toBool());
    EXPECT_NE(Saved().find("\"FFlagDebugSkyGray\": true"), std::string::npos);
    EXPECT_NE(Saved().find("\"FIntDebugForceMSAASamples\": 4"), std::string::npos);
    EXPECT_EQ(backend_->restart()->pending(), 1);
}

TEST_F(FFlagsControllerTest, DiscardPutsBackWhatWasSaved) {
    FFlagsController& flags = Load();
    ASSERT_TRUE(flags.setValue(QStringLiteral("FIntMine"), QStringLiteral("5")));
    EXPECT_EQ(Field(flags, QStringLiteral("FIntMine"), QStringLiteral("kind")).toString(), QStringLiteral("custom"));
    EXPECT_EQ(Field(flags, QStringLiteral("FIntMine"), QStringLiteral("value")).toString(), QStringLiteral("5"));
    EXPECT_FALSE(flags.setValue(QStringLiteral("FIntOther"), QStringLiteral("nope")));
    EXPECT_FALSE(flags.error().isEmpty());
    ASSERT_TRUE(flags.create(QStringLiteral("Second")));
    EXPECT_EQ(flags.preset(), QStringLiteral("Second"));
    EXPECT_EQ(flags.presets().size(), 2);
    flags.discard();
    EXPECT_FALSE(flags.dirty());
    EXPECT_TRUE(flags.error().isEmpty());
    EXPECT_EQ(flags.presets(), QStringList{QStringLiteral("My setup")});
    EXPECT_EQ(flags.flags()->Find("key", QStringLiteral("FIntMine")), -1);
}

TEST_F(FFlagsControllerTest, PresetNamesAreCheckedBeforeTheyAreUsed) {
    FFlagsController& flags = Load();
    EXPECT_EQ(flags.nameProblem(QStringLiteral("  "), false), QStringLiteral("A preset needs a name."));
    EXPECT_EQ(flags.nameProblem(QStringLiteral("My setup"), false),
              QStringLiteral("There is already a preset called My setup."));
    EXPECT_TRUE(flags.nameProblem(QStringLiteral("My setup"), true).isEmpty());
    EXPECT_NE(flags.suggestName(QStringLiteral("My setup")), QStringLiteral("My setup"));
    EXPECT_FALSE(flags.removePreset());
    ASSERT_TRUE(flags.duplicate(QStringLiteral("Copy")));
    ASSERT_TRUE(flags.rename(QStringLiteral("Renamed")));
    EXPECT_EQ(flags.preset(), QStringLiteral("Renamed"));
    ASSERT_TRUE(flags.removePreset());
    EXPECT_EQ(flags.presets(), QStringList{QStringLiteral("My setup")});
    EXPECT_FALSE(flags.choose(QStringLiteral("Gone")));
}

TEST_F(FFlagsControllerTest, SearchAndFiltersNarrowTheList) {
    FFlagsController& flags = Load();
    ASSERT_TRUE(flags.setOn(sky_, true));
    flags.setFilter(QStringLiteral("on"));
    EXPECT_EQ(flags.flags()->count(), 1);
    flags.setFilter(QStringLiteral("changed"));
    EXPECT_EQ(flags.flags()->count(), 1);
    flags.setFilter(QStringLiteral("all"));
    flags.setQuery(QStringLiteral("msaa"));
    EXPECT_GE(flags.flags()->count(), 1);
    EXPECT_GE(flags.flags()->Find("key", msaa_), 0);
    flags.setQuery(QStringLiteral("zzzz-nothing"));
    EXPECT_EQ(flags.flags()->count(), 0);
}

TEST_F(FFlagsControllerTest, TextEditsWorkOnTheStagedFlagsAndSayWhereTheyAreWrong) {
    FFlagsController& flags = Load();
    ASSERT_TRUE(flags.setOn(sky_, true));
    EXPECT_NE(flags.text().indexOf(sky_), -1);
    const QVariantMap bad = flags.applyText(QStringLiteral("{\n  \"FIntA\": 1,\n  oops\n}\n"));
    EXPECT_FALSE(bad.value(QStringLiteral("ok")).toBool());
    EXPECT_EQ(bad.value(QStringLiteral("line")).toInt(), 3);
    EXPECT_FALSE(bad.value(QStringLiteral("message")).toString().isEmpty());
    const QVariantMap good = flags.applyText(QStringLiteral("{\n  \"FIntA\": 1\n}\n"));
    EXPECT_TRUE(good.value(QStringLiteral("ok")).toBool());
    EXPECT_GE(flags.flags()->Find("key", QStringLiteral("FIntA")), 0);
    EXPECT_FALSE(Field(flags, sky_, QStringLiteral("on")).toBool());
}

TEST_F(FFlagsControllerTest, AnEditFromOutsideReloadsACleanListAndWarnsADirtyOne) {
    FFlagsController& flags = Load();
    ASSERT_TRUE(flags.setOn(sky_, true));
    flags.save();
    ASSERT_TRUE(WaitFor([&] { return !flags.busy() && !flags.dirty(); }));

    WriteFile(config_root() / "fflags.json", "{\n  \"FIntFromOutside\": 7\n}\n");
    ASSERT_TRUE(WaitFor([&] { return flags.flags()->Find("key", QStringLiteral("FIntFromOutside")) >= 0; }));
    EXPECT_FALSE(flags.changedOnDisk());
    ASSERT_TRUE(WaitFor([&] { return !flags.busy(); }));

    ASSERT_TRUE(flags.setValue(QStringLiteral("FIntMine"), QStringLiteral("1")));
    WriteFile(config_root() / "fflags.json", "{\n  \"FIntFromOutside\": 8\n}\n");
    ASSERT_TRUE(WaitFor([&] { return flags.changedOnDisk(); }));
    EXPECT_TRUE(flags.dirty());
    flags.save();
    ASSERT_TRUE(WaitFor([&] { return !flags.busy(); }));
    EXPECT_FALSE(flags.error().isEmpty());
    flags.discard();
    ASSERT_TRUE(WaitFor([&] { return !flags.busy() && !flags.changedOnDisk(); }));
    EXPECT_EQ(Field(flags, QStringLiteral("FIntFromOutside"), QStringLiteral("value")).toString(), QStringLiteral("8"));
}

}
}
