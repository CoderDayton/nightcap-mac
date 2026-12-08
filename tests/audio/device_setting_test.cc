// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/audio/device_setting.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace nightcap::audio {
namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

const std::vector<DeviceEntry> kDevices{{7, "Speakers"}, {9, "Headset"}, {12, "Headset"}, {4294967295u, "Max"}};

TEST(AudioDeviceSetting, RejectsEmptyLongAndControlBytes) {
    const auto empty = validate_setting("");
    ASSERT_FALSE(empty);
    EXPECT_TRUE(contains(empty.error().message, "empty")) << empty.error().message;

    EXPECT_TRUE(validate_setting(std::string(512, 'a')));
    const auto longer = validate_setting(std::string(513, 'a'));
    ASSERT_FALSE(longer);
    EXPECT_TRUE(contains(longer.error().message, "512")) << longer.error().message;

    for (const char bad : {'\0', '\n', '\x1f', '\x7f'}) {
        const auto control = validate_setting(std::string("Spea") + bad + "kers");
        ASSERT_FALSE(control);
        EXPECT_TRUE(contains(control.error().message, "control")) << control.error().message;
    }
    EXPECT_TRUE(validate_setting("Caf\xc3\xa9 Speakers"));
}

TEST(AudioDeviceSetting, ValidationAppliesToBothDirections) {
    EXPECT_FALSE(match_setting(Direction::kPlayback, "", kDevices));
    EXPECT_FALSE(match_setting(Direction::kRecording, std::string(600, 'x'), kDevices));
    EXPECT_FALSE(match_setting(Direction::kPlayback, "Spea\tkers", kDevices));
}

TEST(AudioDeviceSetting, DefaultPicksTheDefaultDevice) {
    for (const Direction direction : {Direction::kPlayback, Direction::kRecording}) {
        const auto choice = match_setting(direction, "default", kDevices);
        ASSERT_TRUE(choice) << choice.error().message;
        EXPECT_TRUE(choice->is_default);
        const auto none = match_setting(direction, "default", {});
        ASSERT_TRUE(none) << none.error().message;
        EXPECT_TRUE(none->is_default);
    }
}

TEST(AudioDeviceSetting, ExactNameMatch) {
    const auto choice = match_setting(Direction::kPlayback, "Speakers", kDevices);
    ASSERT_TRUE(choice) << choice.error().message;
    EXPECT_FALSE(choice->is_default);
    EXPECT_EQ(choice->id, 7u);
    EXPECT_EQ(choice->name, "Speakers");

    const auto input = match_setting(Direction::kRecording, "Speakers", kDevices);
    ASSERT_TRUE(input) << input.error().message;
    EXPECT_EQ(input->id, 7u);
}

TEST(AudioDeviceSetting, NoMatchIsUnavailableAndQuotesTheName) {
    for (const char* wanted : {"speakers", "Speakers ", "Default", "Mic"}) {
        for (const Direction direction : {Direction::kPlayback, Direction::kRecording}) {
            const auto choice = match_setting(direction, wanted, kDevices);
            ASSERT_FALSE(choice) << wanted;
            EXPECT_TRUE(contains(choice.error().message, "unavailable")) << choice.error().message;
            EXPECT_TRUE(contains(choice.error().message, std::string("\"") + wanted + "\"")) << choice.error().message;
        }
    }
}

TEST(AudioDeviceSetting, DuplicateOutputNameSuggestsDefault) {
    const auto choice = match_setting(Direction::kPlayback, "Headset", kDevices);
    ASSERT_FALSE(choice);
    EXPECT_TRUE(contains(choice.error().message, "default")) << choice.error().message;
    EXPECT_FALSE(contains(choice.error().message, "id:")) << choice.error().message;
}

TEST(AudioDeviceSetting, DuplicateInputNameSuggestsId) {
    const auto choice = match_setting(Direction::kRecording, "Headset", kDevices);
    ASSERT_FALSE(choice);
    EXPECT_TRUE(contains(choice.error().message, "id:")) << choice.error().message;
}

TEST(AudioDeviceSetting, InputIdPicksByNumber) {
    auto choice = match_setting(Direction::kRecording, "id:12", kDevices);
    ASSERT_TRUE(choice) << choice.error().message;
    EXPECT_FALSE(choice->is_default);
    EXPECT_EQ(choice->id, 12u);
    EXPECT_EQ(choice->name, "Headset");
    choice = match_setting(Direction::kRecording, "id:4294967295", kDevices);
    ASSERT_TRUE(choice) << choice.error().message;
    EXPECT_EQ(choice->id, 4294967295u);
}

TEST(AudioDeviceSetting, InputIdMustBeAValidNumber) {
    for (const char* bad :
         {"id:", "id:0", "id:00", "id:-1", "id:+5", "id: 9", "id:9 ", "id:0x9", "id:4294967296",
          "id:99999999999999999999", "id:9a"}) {
        const auto choice = match_setting(Direction::kRecording, bad, kDevices);
        ASSERT_FALSE(choice) << bad;
        EXPECT_TRUE(contains(choice.error().message, "invalid")) << bad << ": " << choice.error().message;
    }
}

TEST(AudioDeviceSetting, InputIdNotListedIsUnavailable) {
    const auto choice = match_setting(Direction::kRecording, "id:8", kDevices);
    ASSERT_FALSE(choice);
    EXPECT_TRUE(contains(choice.error().message, "unavailable")) << choice.error().message;
    EXPECT_TRUE(contains(choice.error().message, "id:8")) << choice.error().message;
}

TEST(AudioDeviceSetting, OutputTreatsIdFormAsAName) {
    const auto choice = match_setting(Direction::kPlayback, "id:7", kDevices);
    ASSERT_FALSE(choice);
    EXPECT_TRUE(contains(choice.error().message, "unavailable")) << choice.error().message;

    const std::vector<DeviceEntry> named{{3, "id:7"}};
    const auto named_choice = match_setting(Direction::kPlayback, "id:7", named);
    ASSERT_TRUE(named_choice) << named_choice.error().message;
    EXPECT_EQ(named_choice->id, 3u);
}

}
}
