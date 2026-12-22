// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/vrr_controller.h"

#include <gtest/gtest.h>

namespace nightcap::ui {
namespace {

const QString kScreen = QStringLiteral("DP-3");

TEST(VrrSettingTest, KdeNeverIsOffAndTheRestAreOn) {
    const auto read = [](const char* policy) {
        return KdeVrrSetting(QByteArray(R"({"outputs":[{"name":"DP-3")") + policy + "}]}", kScreen);
    };
    EXPECT_EQ(read(R"(,"vrrPolicy":0)"), VrrSetting::kOff);
    EXPECT_EQ(read(R"(,"vrrPolicy":1)"), VrrSetting::kOn);
    EXPECT_EQ(read(R"(,"vrrPolicy":2)"), VrrSetting::kOn);
    EXPECT_EQ(read(""), VrrSetting::kUnknown);
    EXPECT_EQ(KdeVrrSetting({}, kScreen), VrrSetting::kUnknown);
}

QByteArray Mutter(const char* current_mode, const char* other_mode) {
    const auto mode = [](const char* kind, bool current) {
        return QByteArray(R"(["id",1,1,120.0,1.0,[1.0],{"is-current":{"type":"b","data":)") +
               (current ? "true" : "false") + R"(},"refresh-rate-mode":{"type":"s","data":")" + kind + R"("}}])";
    };
    return QByteArray(R"({"type":"x","data":[1,[[["DP-3","v","p","s"],[)") + mode(current_mode, true) + "," +
           mode(other_mode, false) + "],{}]],[],{}]}";
}

TEST(VrrSettingTest, GnomeFollowsTheCurrentMode) {
    EXPECT_EQ(GnomeVrrSetting(Mutter("variable", "fixed"), kScreen), VrrSetting::kOn);
    EXPECT_EQ(GnomeVrrSetting(Mutter("fixed", "variable"), kScreen), VrrSetting::kOff);
    EXPECT_EQ(GnomeVrrSetting(Mutter("fixed", "fixed"), kScreen), VrrSetting::kUnknown);
    EXPECT_EQ(GnomeVrrSetting(Mutter("variable", "fixed"), QStringLiteral("DP-1")), VrrSetting::kUnknown);
}

TEST(VrrSettingTest, SwayReportsItsStatus) {
    const auto read = [](const char* status) {
        return SwayVrrSetting(QByteArray(R"([{"name":"DP-3","adaptive_sync_status":")") + status + R"("}])", kScreen);
    };
    EXPECT_EQ(read("enabled"), VrrSetting::kOn);
    EXPECT_EQ(read("disabled"), VrrSetting::kOff);
    EXPECT_EQ(SwayVrrSetting("[]", kScreen), VrrSetting::kUnknown);
}

}
}
