// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QSignalSpy>
#include <QUrl>

#include <set>

#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

using test_support::ReadFile;
using test_support::WriteFile;

class ConfigControllerTest : public BridgeTest {
protected:
    ConfigController& Open(std::string_view initial = "version: 1\n") {
        WriteFile(config_file(), initial);
        return *Start().config();
    }

    static std::set<QString> RowsChanged(const QSignalSpy& spy, const SettingsList& list) {
        std::set<QString> keys;
        for (const QList<QVariant>& call : spy) {
            const QModelIndex index = call.at(0).toModelIndex();
            keys.insert(list.data(index, SettingsList::KeyRole).toString());
        }
        return keys;
    }
};

TEST_F(ConfigControllerTest, AnEditSavesAndSignalsExactlyTheKeysItChanged) {
    ConfigController& config = Open();
    ASSERT_TRUE(config.ready()) << config.problem().toStdString();
    SettingItem* fps = config.item(QStringLiteral("overlay.fps"));
    SettingItem* position = config.item(QStringLiteral("overlay.position"));
    SettingItem* title = config.item(QStringLiteral("window.title"));
    ASSERT_NE(fps, nullptr);
    ASSERT_NE(position, nullptr);
    ASSERT_NE(title, nullptr);
    EXPECT_FALSE(position->active());
    EXPECT_FALSE(position->inactiveReason().isEmpty());

    QSignalSpy rows(config.settings(), &QAbstractItemModel::dataChanged);
    QSignalSpy saved(&config, &ConfigController::saved);
    QSignalSpy fps_value(fps, &SettingItem::valueChanged);
    QSignalSpy position_state(position, &SettingItem::stateChanged);
    QSignalSpy title_value(title, &SettingItem::valueChanged);
    QSignalSpy title_state(title, &SettingItem::stateChanged);

    ASSERT_TRUE(fps->set(true));
    EXPECT_EQ(fps_value.count(), 1);
    EXPECT_EQ(position_state.count(), 1);
    EXPECT_EQ(title_value.count() + title_state.count(), 0);
    EXPECT_TRUE(position->active());
    ASSERT_EQ(saved.count(), 1);
    const QStringList keys = saved.at(0).at(0).toStringList();
    EXPECT_TRUE(keys.contains(QStringLiteral("overlay.fps")));
    EXPECT_TRUE(keys.contains(QStringLiteral("overlay.position")));
    EXPECT_EQ(RowsChanged(rows, *config.settings()), std::set<QString>(keys.begin(), keys.end()));
    EXPECT_EQ(config.status(), QStringLiteral("Frame rate set to On"));
    EXPECT_NE(ReadFile(config_file()).find("fps: true"), std::string::npos);

    rows.clear();
    ASSERT_TRUE(fps->set(true));
    EXPECT_EQ(rows.count(), 0);
    EXPECT_EQ(saved.count(), 1);
}

TEST_F(ConfigControllerTest, UndoAndRedoWalkTheSavedChanges) {
    ConfigController& config = Open();
    SettingItem* title = config.item(QStringLiteral("window.title"));
    ASSERT_NE(title, nullptr);
    const QVariant before = title->value();
    EXPECT_FALSE(config.canUndo());
    QSignalSpy history(&config, &ConfigController::historyChanged);
    ASSERT_TRUE(title->set(QStringLiteral("Mine")));
    EXPECT_TRUE(title->changed());
    EXPECT_TRUE(config.canUndo());
    EXPECT_GE(history.count(), 1);
    QSignalSpy flushed(&config, &ConfigController::flushRequested);
    ASSERT_TRUE(config.undo());
    EXPECT_EQ(flushed.count(), 1);
    EXPECT_EQ(title->value(), before);
    EXPECT_TRUE(config.canRedo());
    EXPECT_FALSE(config.undo());
    ASSERT_TRUE(config.redo());
    EXPECT_EQ(title->value().toString(), QStringLiteral("Mine"));
    title->reset();
    EXPECT_FALSE(title->changed());
}

TEST_F(ConfigControllerTest, AnEditOverAHandEditIsRefusedAndSaidOnTheRow) {
    ConfigController& config = Open();
    SettingItem* vsync = config.item(QStringLiteral("graphics.vsync"));
    ASSERT_NE(vsync, nullptr);
    WriteFile(config_file(), "version: 1\ngraphics:\n  vsync: off\n");
    QSignalSpy errors(vsync, &SettingItem::errorChanged);
    QSignalSpy saved(&config, &ConfigController::saved);
    EXPECT_FALSE(vsync->choose(QStringLiteral("on")));
    EXPECT_EQ(errors.count(), 1);
    EXPECT_TRUE(vsync->error().contains(QStringLiteral("changed on disk"))) << vsync->error().toStdString();
    EXPECT_EQ(saved.count(), 0);
    EXPECT_NE(ReadFile(config_file()).find("vsync: off"), std::string::npos);

    QSignalSpy refreshed(&config, &ConfigController::refreshed);
    config.refresh();
    ASSERT_EQ(refreshed.count(), 1);
    EXPECT_EQ(refreshed.at(0).at(0).toStringList(), QStringList{QStringLiteral("graphics.vsync")});
    EXPECT_EQ(vsync->choice(), QStringLiteral("off"));
    EXPECT_TRUE(vsync->choose(QStringLiteral("on")));
    EXPECT_TRUE(vsync->error().isEmpty());
}

TEST_F(ConfigControllerTest, SharpeningLosesItsOffChoiceWhileAntiAliasingIsOn) {
    ConfigController& config = Open();
    SettingItem* sharpness = config.item(QStringLiteral("graphics.sharpness"));
    SettingItem* anti_aliasing = config.item(QStringLiteral("graphics.anti_aliasing"));
    ASSERT_NE(sharpness, nullptr);
    ASSERT_NE(anti_aliasing, nullptr);
    const auto offers_off = [&] {
        for (const QVariant& entry : sharpness->choices()) {
            if (entry.toMap().value(QStringLiteral("value")).toString() == QStringLiteral("0")) return true;
        }
        return false;
    };
    EXPECT_EQ(sharpness->minimum(), 20);
    EXPECT_EQ(sharpness->number(), 0);
    EXPECT_TRUE(offers_off());
    QSignalSpy shown(sharpness, &SettingItem::valueChanged);
    QSignalSpy offered(sharpness, &SettingItem::choicesChanged);
    ASSERT_TRUE(anti_aliasing->choose(QStringLiteral("smaa")));
    EXPECT_GE(shown.count(), 1);
    EXPECT_GE(offered.count(), 1);
    EXPECT_EQ(sharpness->number(), 80);
    EXPECT_EQ(sharpness->choice(), QStringLiteral("80"));
    EXPECT_FALSE(offers_off());
    ASSERT_TRUE(sharpness->setNumber(3));
    EXPECT_EQ(sharpness->number(), 20);
    ASSERT_TRUE(anti_aliasing->choose(QString()));
    EXPECT_EQ(sharpness->number(), 20) << "a chosen amount stays";
    EXPECT_TRUE(offers_off());
    ASSERT_TRUE(sharpness->choose(QStringLiteral("0")));
    EXPECT_EQ(sharpness->number(), 0);
}

TEST_F(ConfigControllerTest, TogglesAndOnOffChoicesAreDrawnAsOffAndOn) {
    ConfigController& config = Open();
    for (const char* key : {"graphics.vsync", "window.high_dpi", "overlay.location"}) {
        ASSERT_NE(config.item(QString::fromLatin1(key)), nullptr) << key;
        EXPECT_TRUE(config.item(QString::fromLatin1(key))->switchable()) << key;
    }
    for (const char* key : {"graphics.anti_aliasing", "graphics.present_mode", "performance.gamemode"}) {
        ASSERT_NE(config.item(QString::fromLatin1(key)), nullptr) << key;
        EXPECT_FALSE(config.item(QString::fromLatin1(key))->switchable()) << key;
    }
}

TEST_F(ConfigControllerTest, PickingAPresentModeGreysOutVsync) {
    ConfigController& config = Open();
    SettingItem* vsync = config.item(QStringLiteral("graphics.vsync"));
    SettingItem* present = config.item(QStringLiteral("graphics.present_mode"));
    ASSERT_NE(vsync, nullptr);
    ASSERT_NE(present, nullptr);
    EXPECT_TRUE(vsync->active());
    QSignalSpy state(vsync, &SettingItem::stateChanged);
    ASSERT_TRUE(present->choose(QStringLiteral("immediate")));
    EXPECT_GE(state.count(), 1);
    EXPECT_FALSE(vsync->active());
    EXPECT_EQ(vsync->inactiveReason(), QStringLiteral("Present mode decides"));
    ASSERT_TRUE(present->choose(QStringLiteral("")));
    EXPECT_TRUE(vsync->active());
}

TEST_F(ConfigControllerTest, TheRuntimeIsANamedChoiceOrAManifestFile) {
    ConfigController& config = Open();
    SettingItem* runtime = config.item(QStringLiteral("vr.runtime"));
    ASSERT_NE(runtime, nullptr);
    EXPECT_EQ(runtime->kind(), SettingItem::ChoiceOrFile);
    EXPECT_EQ(runtime->choice(), QStringLiteral("auto"));

    ASSERT_TRUE(runtime->choose(QStringLiteral("monado")));
    EXPECT_NE(ReadFile(config_file()).find("runtime: monado"), std::string::npos);

    // Custom only opens the file field; nothing is saved until a file is picked.
    QSignalSpy saved(&config, &ConfigController::saved);
    ASSERT_TRUE(runtime->choose(QStringLiteral("custom")));
    EXPECT_EQ(runtime->choice(), QStringLiteral("custom"));
    EXPECT_EQ(saved.count(), 0);
    EXPECT_EQ(ReadFile(config_file()).find("custom"), std::string::npos);
    ASSERT_TRUE(runtime->set(QUrl::fromLocalFile(QStringLiteral("/opt/xr/runtime.json"))));
    EXPECT_NE(ReadFile(config_file()).find("runtime: /opt/xr/runtime.json"), std::string::npos);
    EXPECT_EQ(runtime->choice(), QStringLiteral("custom"));

    ASSERT_TRUE(runtime->choose(QStringLiteral("auto")));
    EXPECT_EQ(runtime->choice(), QStringLiteral("auto"));

    runtime->SetChoiceNotes({{QStringLiteral("steamvr"), QStringLiteral("not installed")}});
    bool noted = false;
    for (const QVariant& entry : runtime->choices()) {
        const QVariantMap choice = entry.toMap();
        if (choice.value(QStringLiteral("value")) == QStringLiteral("steamvr")) {
            noted = choice.value(QStringLiteral("label")) == QStringLiteral("SteamVR (not installed)");
        }
    }
    EXPECT_TRUE(noted);
}

TEST_F(ConfigControllerTest, AnEditFromOutsideShowsUpWithoutBeingAsked) {
    ConfigController& config = Open();
    SettingItem* title = config.item(QStringLiteral("window.title"));
    ASSERT_NE(title, nullptr);
    QSignalSpy values(title, &SettingItem::valueChanged);
    WriteFile(config_file(), "version: 1\nwindow:\n  title: From outside\n");
    ASSERT_TRUE(WaitFor([&] { return values.count() > 0; }));
    EXPECT_EQ(title->value().toString(), QStringLiteral("From outside"));
    EXPECT_EQ(backend_->status(), QStringLiteral("config.yaml changed on disk"));
    EXPECT_FALSE(backend_->statusUndo());
}

TEST_F(ConfigControllerTest, AFileThatCannotBeReadIsAProblemNotACrash) {
    ConfigController& config = Open("version: [1\n");
    EXPECT_FALSE(config.ready());
    EXPECT_FALSE(config.problem().isEmpty());
    EXPECT_EQ(config.file(), QString::fromStdString(config_file().string()));
    SettingItem* title = config.item(QStringLiteral("window.title"));
    ASSERT_NE(title, nullptr);
    EXPECT_FALSE(title->set(QStringLiteral("x")));
    EXPECT_EQ(ReadFile(config_file()), "version: [1\n");
}

TEST_F(ConfigControllerTest, TheFrameRateRowKeepsItsCustomNumber) {
    ConfigController& config = Open();
    SettingItem* rate = config.item(QStringLiteral("graphics.frame_rate_limit"));
    ASSERT_NE(rate, nullptr);
    EXPECT_EQ(rate->kind(), SettingItem::FrameRate);
    ASSERT_TRUE(rate->choose(QStringLiteral("custom")));
    EXPECT_EQ(rate->number(), settings::kDefaultCustomFrameRate);
    ASSERT_TRUE(rate->setNumber(144));
    EXPECT_EQ(rate->choice(), QStringLiteral("custom"));
    ASSERT_TRUE(rate->choose(QStringLiteral("display")));
    EXPECT_EQ(rate->number(), 144);
    ASSERT_TRUE(rate->choose(QStringLiteral("custom")));
    EXPECT_EQ(rate->number(), 144);
    EXPECT_EQ(config.status(), QStringLiteral("Frame rate limit set to 144 fps"));
}

TEST_F(ConfigControllerTest, VrrGreysOutPresentModeAndVsync) {
    ConfigController& config = Open();
    SettingItem* rate = config.item(QStringLiteral("graphics.frame_rate_limit"));
    SettingItem* present = config.item(QStringLiteral("graphics.present_mode"));
    SettingItem* vsync = config.item(QStringLiteral("graphics.vsync"));
    ASSERT_TRUE(rate != nullptr && present != nullptr && vsync != nullptr);
    EXPECT_TRUE(present->active());
    EXPECT_TRUE(vsync->active());
    ASSERT_TRUE(rate->choose(QStringLiteral("vrr")));
    EXPECT_FALSE(present->active());
    EXPECT_FALSE(vsync->active());
    config.SetVrrUnavailable(true);
    EXPECT_TRUE(present->active());
    EXPECT_TRUE(vsync->active());
}

TEST_F(ConfigControllerTest, ABlockedChoiceCannotBePicked) {
    ConfigController& config = Open();
    SettingItem* rate = config.item(QStringLiteral("graphics.frame_rate_limit"));
    ASSERT_NE(rate, nullptr);
    rate->SetChoiceState(QStringLiteral("vrr"), QStringLiteral("no"), {});
    EXPECT_FALSE(rate->choose(QStringLiteral("vrr")));
    EXPECT_NE(rate->choice(), QStringLiteral("vrr"));
    rate->SetChoiceState(QStringLiteral("vrr"), {}, {});
    EXPECT_TRUE(rate->choose(QStringLiteral("vrr")));
    EXPECT_EQ(rate->choice(), QStringLiteral("vrr"));
}

TEST_F(ConfigControllerTest, APresetSliderShowsCustomUntilAPresetIsPicked) {
    ConfigController& config = Open();
    SettingItem* scale = config.item(QStringLiteral("graphics.render_scale"));
    ASSERT_NE(scale, nullptr);
    EXPECT_EQ(scale->kind(), SettingItem::PresetSlider);
    EXPECT_EQ(scale->choice(), QStringLiteral("67"));
    ASSERT_TRUE(scale->choose(QStringLiteral("50")));
    EXPECT_EQ(scale->number(), 50);
    ASSERT_TRUE(scale->choose(QStringLiteral("custom")));
    EXPECT_EQ(scale->number(), 50);
    ASSERT_TRUE(scale->setNumber(59));
    EXPECT_EQ(scale->choice(), QStringLiteral("custom"));
    ASSERT_TRUE(scale->setNumber(83));
    ASSERT_TRUE(scale->choose(QStringLiteral("77")));
    EXPECT_EQ(scale->choice(), QStringLiteral("77"));
    EXPECT_NE(ReadFile(config_file()).find("render_scale: 77"), std::string::npos);
}

TEST_F(ConfigControllerTest, ActionsOpenFoldersAndAskBeforeClearing) {
    ConfigController& config = Open();
    QSignalSpy clear(backend_.get(), &Backend::clearCacheRequested);
    config.item(QStringLiteral("config_folder"))->trigger();
    config.item(QStringLiteral("asset_folder"))->trigger();
    config.item(QStringLiteral("roblox_cache"))->trigger();
    ASSERT_EQ(opened_.size(), 2U);
    EXPECT_EQ(opened_[0], QUrl::fromLocalFile(QString::fromStdString(config_root().string())));
    EXPECT_TRUE(std::filesystem::is_directory(root() / "data" / "assets"));
    EXPECT_EQ(clear.count(), 1);
}

TEST_F(ConfigControllerTest, DeviceRowsOfferWhatIsPluggedInAndKeepASavedName) {
    ConfigController& config = Open();
    backend_->audio()->refresh();
    backend_->gpus()->refresh();
    ASSERT_TRUE(WaitFor([&] { return backend_->audio()->listed() && backend_->gpus()->listed(); }));
    int devices = 0;
    for (const settings::Setting& setting : settings::Catalogue()) {
        if (setting.control != settings::Control::kDevice) continue;
        ++devices;
        const SettingItem* item = config.Find(setting.key);
        ASSERT_NE(item, nullptr);
        EXPECT_GE(item->choices().size(), 2) << setting.key;
    }
    EXPECT_GT(devices, 0);
    EXPECT_TRUE(backend_->audio()->note().isEmpty());
    EXPECT_EQ(config.Find("graphics.gpu")->choices().size(), 3);
}

TEST_F(ConfigControllerTest, AMissingGpuIsMarkedInGpuWords) {
    ConfigController& config = Open("version: 1\ngraphics:\n  gpu: Intel Arc A770@11111111111111111111111111111111\n");
    backend_->gpus()->refresh();
    ASSERT_TRUE(WaitFor([&] { return backend_->gpus()->listed(); }));
    const QVariantList choices = config.Find("graphics.gpu")->choices();
    ASSERT_FALSE(choices.isEmpty());
    EXPECT_EQ(choices.back().toMap().value(QStringLiteral("label")).toString(),
              QStringLiteral("Intel Arc A770 (not found)"));
}

}
}
