// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <set>
#include <vector>

#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

using settings::Control;
using settings::FrameRate;
using settings::Setting;
using settings::Value;

std::vector<Value> Samples(const Setting& setting) {
    switch (setting.control) {
    case Control::kToggle: return {true, false};
    case Control::kChoice: {
        std::vector<Value> values;
        for (const settings::Choice& choice : setting.choices) values.emplace_back(std::string(choice.value));
        return values;
    }
    case Control::kFrameRate:
        return {
            FrameRate{FrameRate::Mode::kUnmanaged, 0}, FrameRate{FrameRate::Mode::kDisplay, 0},
            FrameRate{FrameRate::Mode::kUnlimited, 0}, FrameRate{FrameRate::Mode::kFixed, 144}};
    case Control::kNumber:
    case Control::kSlider: return {std::int64_t{setting.minimum}, std::int64_t{setting.maximum}};
    case Control::kText:
    case Control::kSecret: return {std::string("Hello there"), std::string("ünïcode {place_name}"), std::monostate{}};
    case Control::kHostPort: return {std::string("127.0.0.1:8080"), std::monostate{}};
    case Control::kDevice: return {std::string("Speakers"), std::string()};
    case Control::kFile: return {std::filesystem::path("/tmp/a folder/ca.pem"), std::monostate{}};
    case Control::kPicture: return {std::filesystem::path("/tmp/a folder/sky.png"), std::monostate{}};
    case Control::kChoiceOrFile:
        return {std::string("monado"), std::string("/tmp/a folder/runtime.json"), std::monostate{}};
    case Control::kKey: return {std::string("off"), std::string("mouse_4")};
    case Control::kAction: return {};
    }
    return {};
}

TEST(ValueConvertTest, EveryControlKeepsItsValueThroughQmlAndBack) {
    std::set<Control> seen;
    for (const Setting& setting : settings::Catalogue()) {
        seen.insert(setting.control);
        for (const Value& value : Samples(setting)) {
            const Value back = FromVariant(setting, ToVariant(setting, value));
            EXPECT_TRUE(settings::SameValue(setting, back, value))
                << setting.key << ": " << settings::FormatValue(setting, value).value_or("(unset)") << " came back as "
                << settings::FormatValue(setting, back).value_or("(unset)");
        }
    }
    for (const Control control :
         {Control::kToggle, Control::kChoice, Control::kFrameRate, Control::kNumber, Control::kSlider, Control::kText,
          Control::kSecret, Control::kFile, Control::kPicture, Control::kChoiceOrFile, Control::kDevice,
          Control::kHostPort, Control::kAction, Control::kKey}) {
        EXPECT_TRUE(seen.contains(control)) << "no setting uses control " << static_cast<int>(control);
    }
}

TEST(ValueConvertTest, TextIsTrimmedAndEmptyTextUnsets) {
    const Setting* title = settings::FindSetting("window.title");
    ASSERT_NE(title, nullptr);
    EXPECT_TRUE(
        settings::SameValue(*title, FromVariant(*title, QStringLiteral("  Mine  ")), Value(std::string("Mine"))));
    EXPECT_TRUE(std::holds_alternative<std::monostate>(FromVariant(*title, QStringLiteral("   "))));
    EXPECT_TRUE(std::holds_alternative<std::monostate>(FromVariant(*title, QVariant())));
}

TEST(ValueConvertTest, NumbersAreClampedAndFrameRatesNameTheirChoice) {
    const Setting* limit = settings::FindSetting("performance.memory_limit_mb");
    ASSERT_NE(limit, nullptr);
    const Value high = FromVariant(*limit, QVariant(static_cast<qlonglong>(limit->maximum) + 5000));
    EXPECT_TRUE(settings::SameValue(*limit, high, Value(std::int64_t{limit->maximum})));
    EXPECT_EQ(FrameRateChoice(FrameRate{FrameRate::Mode::kFixed, 90}), QStringLiteral("custom"));
    EXPECT_EQ(MakeFrameRate(QStringLiteral("custom"), 90).fixed_fps, 90);
    EXPECT_EQ(MakeFrameRate(QStringLiteral("display"), 90).mode, FrameRate::Mode::kDisplay);
    EXPECT_EQ(MakeFrameRate(QString(), 90).mode, FrameRate::Mode::kUnmanaged);
    EXPECT_EQ(MakeFrameRate(QStringLiteral("vrr"), 90).mode, FrameRate::Mode::kVrr);
    EXPECT_EQ(FrameRateChoice(FrameRate{FrameRate::Mode::kVrr, 0}), QStringLiteral("vrr"));
}

TEST(ValueConvertTest, StatusTextUsesTheLabelsPeopleSee) {
    const Setting* vsync = settings::FindSetting("graphics.vsync");
    const Setting* fps = settings::FindSetting("overlay.fps");
    const Setting* rate = settings::FindSetting("graphics.frame_rate_limit");
    const Setting* password = settings::FindSetting("network.proxy_password");
    ASSERT_NE(vsync, nullptr);
    ASSERT_NE(fps, nullptr);
    ASSERT_NE(rate, nullptr);
    EXPECT_EQ(DisplayText(*vsync, Value(std::string("on"))), QStringLiteral("On"));
    EXPECT_EQ(DisplayText(*fps, Value(false)), QStringLiteral("Off"));
    EXPECT_EQ(DisplayText(*rate, Value(FrameRate{FrameRate::Mode::kFixed, 144})), QStringLiteral("144 fps"));
    ASSERT_NE(password, nullptr);
    EXPECT_EQ(DisplayText(*password, Value(std::string("hunter2"))), QString());
}

}
}
