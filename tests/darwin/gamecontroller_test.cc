// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "darwin/input/gamecontroller.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "probe_image.h"

namespace nightcap::darwin {
namespace {

using testing::probe;
using namespace platform;

constexpr std::int64_t kPad = 7;

GamepadEvent connection(bool connected, bool rumble = false, bool trigger_rumble = false,
                        GamepadFamily family = GamepadFamily::kUnknown, bool remapped = false) {
    GamepadConnectionEvent event;
    event.instance_id = kPad;
    event.connected = connected;
    event.remapped = remapped;
    event.descriptor.family = family;
    event.descriptor.name = "Test Pad";
    event.descriptor.rumble = rumble;
    event.descriptor.trigger_rumble = trigger_rumble;
    return {0, event};
}

struct Rumbled {
    std::int64_t instance;
    GamepadRumble motors;
};
std::vector<Rumbled> g_rumbled;
bool g_rumble_fails = false;
bool record_rumble(std::int64_t instance, const GamepadRumble& motors, std::string* error) {
    g_rumbled.push_back({instance, motors});
    if (g_rumble_fails) *error = "the pad refused";
    return !g_rumble_fails;
}
GamepadRumble last_rumble() { return g_rumbled.empty() ? GamepadRumble{} : g_rumbled.back().motors; }
GamepadEvent button(int which, bool down) {
    return {0, GamepadButtonEvent{kPad, static_cast<std::uint8_t>(which), down}};
}
GamepadEvent axis(int which, int value) {
    return {0, GamepadAxisEvent{kPad, static_cast<std::uint8_t>(which), static_cast<std::int16_t>(value)}};
}

class DarwinGameController : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        attach_thread();
        linker_ = new loader::Linker({});
        linker_->add_host_library(make_libsystem());
        linker_->add_host_library(make_libobjc());
        linker_->add_host_library(make_foundation());
        linker_->add_host_library(make_corefoundation());
        linker_->add_host_library(make_corehaptics());
        linker_->add_host_library(make_gamecontroller());
        attach_objc(*linker_);
        gc::set_rumble_sink(record_rumble);
        const Result<void> loaded =
            linker_->load_executable(std::filesystem::path(NIGHTCAP_DARWIN_FIXTURE_DIR) / "gamecontroller_probe");
        ASSERT_TRUE(loaded) << loaded.error().message;
        set_loaded_images(linker_->images());
        set_linker(linker_);
        char* argv[] = {const_cast<char*>("gamecontroller_probe"), nullptr};
        char* envp[] = {nullptr};
        ASSERT_TRUE(linker_->run_initializers(1, argv, envp));
        call("_probe_observe");
    }

    void SetUp() override {
        g_rumbled.clear();
        g_rumble_fails = false;
    }
    void TearDown() override {
        for (int motor = 0; motor < 4; ++motor) motor_close(motor);
        send(connection(false));
    }
    static int motor_open(int which) { return probe<int (*)(int)>(linker_, "_probe_motor_open")(which); }
    static int motor_set(int which, float intensity) {
        return probe<int (*)(int, float)>(linker_, "_probe_motor_set")(which, intensity);
    }
    static void motor_close(int which) { probe<int (*)(int)>(linker_, "_probe_motor_close")(which); }
    static int supports(bool triggers) { return probe<int (*)(int)>(linker_, "_probe_supports")(triggers ? 1 : 0); }

    static int call(const char* name) {
        const auto fn = probe<int (*)()>(linker_, name);
        return fn != nullptr ? fn() : -1;
    }
    static void send(const GamepadEvent& event) {
        gc::push(event);
        gc::flush();
    }
    // A fresh controller with fresh handlers, as a newly plugged pad has.
    static void plug(GamepadFamily family = GamepadFamily::kUnknown) {
        send(connection(true, false, false, family));
        call("_probe_install");
    }
    static int face_pressed(int which) { return probe<int (*)(int)>(linker_, "_probe_face_pressed")(which); }
    static int last_is_face(int which) { return probe<int (*)(int)>(linker_, "_probe_last_is_face")(which); }
    // Presses and releases one SDL position; it must reach the face button `letter` (0..3 = A, B, X, Y) and no other.
    static void expect_face(int position, int letter) {
        send(button(position, true));
        for (int which = 0; which < 4; ++which) {
            EXPECT_EQ(face_pressed(which), which == letter ? 1 : 0) << "position " << position << ", letter " << which;
        }
        EXPECT_EQ(last_is_face(letter), 1) << "position " << position;
        send(button(position, false));
        for (int which = 0; which < 4; ++which) {
            EXPECT_EQ(face_pressed(which), 0) << "position " << position << " released, letter " << which;
        }
        EXPECT_EQ(last_is_face(letter), 1) << "position " << position << " released";
    }

    static loader::Linker* linker_;
};
loader::Linker* DarwinGameController::linker_ = nullptr;

TEST_F(DarwinGameController, ConnectingAddsAControllerAndPostsTheNotification) {
    const int count = call("_probe_controller_count");
    const int connects = call("_probe_connects");
    send(connection(true));
    EXPECT_EQ(call("_probe_controller_count"), count + 1);
    EXPECT_EQ(call("_probe_connects"), connects + 1);
    const auto vendor = probe<const char* (*)()>(linker_, "_probe_vendor");
    EXPECT_STREQ(vendor(), "Test Pad");
    EXPECT_EQ(call("_probe_player"), 2);
    send(connection(true));
    EXPECT_EQ(call("_probe_controller_count"), count + 1);
}

TEST_F(DarwinGameController, ConcurrentControllerQueriesAndEventsAreSerialized) {
    send(connection(true, false, false, GamepadFamily::kXbox));
    const auto count = probe<int (*)()>(linker_, "_probe_controller_count");
    ASSERT_NE(count, nullptr);

    std::atomic<bool> failed = false;
    std::vector<std::thread> queries;
    for (int worker = 0; worker < 4; ++worker) {
        queries.emplace_back([&] {
            attach_thread();
            for (int iteration = 0; iteration < 500; ++iteration) {
                if (count() < 0) failed.store(true, std::memory_order_relaxed);
            }
        });
    }
    for (int iteration = 0; iteration < 250; ++iteration) {
        send(connection(false));
        send(connection(true, false, false, GamepadFamily::kXbox));
    }
    for (std::thread& query : queries) query.join();
    EXPECT_FALSE(failed.load(std::memory_order_relaxed));
    EXPECT_EQ(count(), 1);
}

TEST_F(DarwinGameController, ExposesThePhysicalProfileAndXboxProductCategory) {
    send(connection(true, false, false, GamepadFamily::kXbox));
    EXPECT_EQ(call("_probe_physical_profile_matches_extended"), 1);
    const auto category = probe<const char* (*)()>(linker_, "_probe_product_category");
    ASSERT_NE(category, nullptr);
    EXPECT_STREQ(category(), "Xbox One");
}

TEST_F(DarwinGameController, ExposesNamedButtonsAndElementsThroughThePhysicalProfile) {
    send(connection(true, false, false, GamepadFamily::kXbox));
    EXPECT_EQ(call("_probe_profile_button_count"), 17);
    EXPECT_EQ(call("_probe_profile_element_count"), 24);
    EXPECT_EQ(call("_probe_profile_dpad_count"), 3);
    EXPECT_EQ(call("_probe_profile_axis_count"), 4);
    EXPECT_EQ(call("_probe_profile_button_a_matches"), 1);
    EXPECT_EQ(call("_probe_profile_dpad_matches"), 1);
}

TEST_F(DarwinGameController, TheProfileOffersTheDpadDirectionsAsNamedButtons) {
    send(connection(true, false, false, GamepadFamily::kXbox));
    EXPECT_EQ(call("_probe_profile_dpad_buttons_match"), 1);
    EXPECT_EQ(call("_probe_profile_dpad_buttons_are_elements"), 1);
    EXPECT_EQ(call("_probe_profile_dpad_pressed_mask"), 0);
    send(button(14, true));
    EXPECT_EQ(call("_probe_profile_dpad_pressed_mask"), 0b1000);
    send(button(11, true));
    EXPECT_EQ(call("_probe_profile_dpad_pressed_mask"), 0b1001);
    send(button(14, false));
    send(button(11, false));
    EXPECT_EQ(call("_probe_profile_dpad_pressed_mask"), 0);
}

TEST_F(DarwinGameController, KeyedProfileLookupsSurviveTheirPoolsAndReuseOneTable) {
    send(connection(true, false, false, GamepadFamily::kXbox));
    EXPECT_EQ(call("_probe_profile_lookups_outlive_their_pools"), 1);
    EXPECT_EQ(call("_probe_profile_elements_are_kept"), 1);
}

TEST_F(DarwinGameController, MarksAnalogStickAndTriggerElementsCorrectly) {
    send(connection(true, false, false, GamepadFamily::kXbox));
    EXPECT_EQ(call("_probe_left_thumbstick_is_analog"), 1);
    EXPECT_EQ(call("_probe_right_thumbstick_is_analog"), 1);
    EXPECT_EQ(call("_probe_dpad_is_analog"), 0);
    EXPECT_EQ(call("_probe_left_x_axis_is_analog"), 1);
    EXPECT_EQ(call("_probe_left_y_axis_is_analog"), 1);
    EXPECT_EQ(call("_probe_left_trigger_is_analog"), 1);
    EXPECT_EQ(call("_probe_button_a_is_analog"), 0);
    EXPECT_EQ(call("_probe_button_a_bound_to_gesture"), 0);
}

TEST_F(DarwinGameController, ExportsTheCanonicalGameControllerInputNames) {
    const auto name = probe<const char* (*)()>(linker_, "_probe_input_button_a_constant");
    ASSERT_NE(name, nullptr);
    EXPECT_STREQ(name(), "Button A");
}

TEST_F(DarwinGameController, ExportsAllXboxPaddleInputNames) {
    const auto paddle_one = probe<const char* (*)()>(linker_, "_probe_xbox_paddle_one_constant");
    const auto paddle_two = probe<const char* (*)()>(linker_, "_probe_xbox_paddle_two_constant");
    const auto paddle_three = probe<const char* (*)()>(linker_, "_probe_xbox_paddle_three_constant");
    const auto paddle_four = probe<const char* (*)()>(linker_, "_probe_xbox_paddle_four_constant");
    ASSERT_NE(paddle_one, nullptr);
    ASSERT_NE(paddle_two, nullptr);
    ASSERT_NE(paddle_three, nullptr);
    ASSERT_NE(paddle_four, nullptr);
    EXPECT_STREQ(paddle_one(), "Xbox Paddle One");
    EXPECT_STREQ(paddle_two(), "Xbox Paddle Two");
    EXPECT_STREQ(paddle_three(), "Xbox Paddle Three");
    EXPECT_STREQ(paddle_four(), "Xbox Paddle Four");
}

TEST_F(DarwinGameController, BackgroundControllerMonitoringCanBeToggled) {
    const auto monitor = probe<int (*)(int)>(linker_, "_probe_background_monitoring");
    ASSERT_NE(monitor, nullptr);
    EXPECT_EQ(monitor(1), 1);
    EXPECT_EQ(monitor(0), 0);
}

TEST_F(DarwinGameController, ButtonsCarryValuesAndTellTheirHandlers) {
    plug();
    const int calls = call("_probe_button_calls"), pressed = call("_probe_pressed_calls"),
              pad = call("_probe_pad_calls");
    send(button(0, true));
    EXPECT_EQ(call("_probe_a_percent"), 100);
    EXPECT_EQ(call("_probe_a_pressed"), 1);
    EXPECT_EQ(call("_probe_button_calls"), calls + 1);
    EXPECT_EQ(call("_probe_pressed_calls"), pressed + 1);
    EXPECT_EQ(call("_probe_pad_calls"), pad + 1);
    EXPECT_EQ(call("_probe_last_is_a"), 1);
    send(button(0, true));
    EXPECT_EQ(call("_probe_button_calls"), calls + 1);
    send(button(0, false));
    EXPECT_EQ(call("_probe_a_pressed"), 0);
    EXPECT_EQ(call("_probe_button_calls"), calls + 2);
}

constexpr int kSouth = 0, kEast = 1, kWest = 2, kNorth = 3;
constexpr int kA = 0, kB = 1, kX = 2, kY = 3;

TEST_F(DarwinGameController, XboxFaceButtonsFollowTheirPositions) {
    plug(GamepadFamily::kXbox);
    expect_face(kSouth, kA);
    expect_face(kEast, kB);
    expect_face(kWest, kX);
    expect_face(kNorth, kY);
}

TEST_F(DarwinGameController, SwitchFaceButtonsArriveByTheirPrintedLetter) {
    plug(GamepadFamily::kNintendoSwitch);
    expect_face(kEast, kA);
    expect_face(kSouth, kB);
    expect_face(kNorth, kX);
    expect_face(kWest, kY);
}

TEST_F(DarwinGameController, ARemappedSwitchControllerReleasesWhatItPressed) {
    plug(GamepadFamily::kNintendoSwitch);
    send(button(kEast, true));
    ASSERT_EQ(face_pressed(kA), 1);
    send(connection(true, false, false, GamepadFamily::kNintendoSwitch, true));
    send(connection(true, false, false, GamepadFamily::kUnknown, true));
    send(button(kEast, false));
    for (int which = 0; which < 4; ++which) EXPECT_EQ(face_pressed(which), 0) << "letter " << which;
    expect_face(kEast, kA);
}

TEST_F(DarwinGameController, TheMenuButtonRunsThePausedHandler) {
    plug();
    const int before = call("_probe_pause_calls");
    send(button(6, true));
    EXPECT_EQ(call("_probe_pause_calls"), before + 1);
    send(button(6, false));
    EXPECT_EQ(call("_probe_pause_calls"), before + 1);
}

TEST_F(DarwinGameController, TriggersScaleToZeroThroughOne) {
    plug();
    send(axis(4, 16384));
    EXPECT_EQ(call("_probe_trigger_percent"), 50);
    send(axis(4, 0));
    EXPECT_EQ(call("_probe_trigger_percent"), 0);
}

TEST_F(DarwinGameController, ThumbsticksReportXAndYWithYUp) {
    plug();
    const int before = call("_probe_stick_calls");
    send(axis(0, 32767));
    send(axis(1, -32767));
    EXPECT_EQ(call("_probe_stick_x_percent"), 100);
    EXPECT_EQ(call("_probe_stick_y_percent"), 100);
    EXPECT_EQ(call("_probe_stick_up_percent"), 100);
    EXPECT_EQ(call("_probe_stick_calls"), before + 2);
    EXPECT_EQ(call("_probe_last_is_stick"), 1);
}

TEST_F(DarwinGameController, SticksHaveNoDeadzoneByDefault) {
    plug();
    send(axis(0, 3277));
    EXPECT_NEAR(call("_probe_stick_x_percent"), 10, 1);
    send(axis(0, 0));
}

TEST_F(DarwinGameController, TheStickDeadzoneIsRadialAndRescalesTheRest) {
    set_stick_deadzone(0.2);
    plug();
    send(axis(0, 3277));
    EXPECT_EQ(call("_probe_stick_x_percent"), 0);
    // 60% of the travel is halfway through what is left past 20%.
    send(axis(0, 19661));
    EXPECT_NEAR(call("_probe_stick_x_percent"), 50, 1);
    send(axis(0, 32767));
    EXPECT_EQ(call("_probe_stick_x_percent"), 100);
    // Small on both axes, but past the deadzone together.
    send(axis(0, 4915));
    send(axis(1, -4915));
    EXPECT_GT(call("_probe_stick_x_percent"), 0);
    EXPECT_GT(call("_probe_stick_y_percent"), 0);
    // A full diagonal stays full on both axes.
    send(axis(0, 32767));
    send(axis(1, -32767));
    EXPECT_EQ(call("_probe_stick_x_percent"), 100);
    EXPECT_EQ(call("_probe_stick_y_percent"), 100);
    set_stick_deadzone(0);
    send(axis(0, 0));
    send(axis(1, 0));
}

TEST_F(DarwinGameController, TheStickDeadzoneStaysInRange) {
    set_stick_deadzone(0.9);
    plug();
    send(axis(0, 19661));
    EXPECT_NEAR(call("_probe_stick_x_percent"), 20, 1);
    set_stick_deadzone(std::nan(""));
    send(axis(0, 3277));
    EXPECT_NEAR(call("_probe_stick_x_percent"), 10, 1);
    send(axis(0, 0));
}

TEST_F(DarwinGameController, TheDpadMakesItsDirectionsAnAxis) {
    plug();
    const int before = call("_probe_dpad_calls");
    send(button(11, true));
    EXPECT_EQ(call("_probe_dpad_up_pressed"), 1);
    EXPECT_EQ(call("_probe_dpad_y_percent"), 100);
    send(button(11, false));
    EXPECT_EQ(call("_probe_dpad_y_percent"), 0);
    EXPECT_EQ(call("_probe_dpad_calls"), before + 2);
}

TEST_F(DarwinGameController, APadThatCannotRumbleHasNoHaptics) {
    send(connection(true));
    EXPECT_EQ(call("_probe_has_haptics"), 0);
}

TEST_F(DarwinGameController, HapticsOfferTriggersOnlyWhenThePadHasThem) {
    send(connection(true, true));
    ASSERT_EQ(call("_probe_has_haptics"), 1);
    EXPECT_EQ(supports(false), 1);
    EXPECT_EQ(supports(true), 0);
    EXPECT_EQ(motor_open(0), 1);
    EXPECT_EQ(motor_open(2), 0) << "no trigger engine for a pad without trigger motors";
    EXPECT_EQ(call("_probe_infinite_is_long"), 1);
    send(connection(false));
    send(connection(true, true, true));
    EXPECT_EQ(supports(true), 1);
    EXPECT_EQ(motor_open(2), 1);
}

TEST_F(DarwinGameController, TheClientsRumbleReachesThePad) {
    send(connection(true, true, true));
    for (int motor = 0; motor < 4; ++motor) ASSERT_EQ(motor_open(motor), 1);
    EXPECT_TRUE(g_rumbled.empty()) << "starting an engine does not rumble";

    ASSERT_EQ(motor_set(0, 0.5f), 1);
    ASSERT_EQ(motor_set(1, 1.0f), 1);
    ASSERT_FALSE(g_rumbled.empty());
    EXPECT_EQ(g_rumbled.back().instance, kPad);
    EXPECT_EQ(last_rumble(), (GamepadRumble{32768, 65535, 0, 0}));

    ASSERT_EQ(motor_set(0, 0.25f), 1);
    EXPECT_EQ(last_rumble(), (GamepadRumble{16384, 65535, 0, 0})) << "a running player follows its intensity";
    ASSERT_EQ(motor_set(3, 1.0f), 1);
    EXPECT_EQ(last_rumble().right_trigger, 65535);

    const std::size_t sent = g_rumbled.size();
    ASSERT_EQ(motor_set(1, 1.0f), 1);
    EXPECT_EQ(g_rumbled.size(), sent) << "an unchanged level is not sent again";

    for (int motor = 0; motor < 4; ++motor) ASSERT_EQ(motor_set(motor, 0.0f), 1);
    EXPECT_EQ(last_rumble(), GamepadRumble{});
}

TEST_F(DarwinGameController, OutOfRangeIntensitiesAreClamped) {
    send(connection(true, true));
    ASSERT_EQ(motor_open(0), 1);
    ASSERT_EQ(motor_set(0, 7.0f), 1);
    EXPECT_EQ(last_rumble().low, 65535);
    ASSERT_EQ(motor_set(0, -1.0f), 1);
    EXPECT_EQ(last_rumble().low, 0);
    ASSERT_EQ(motor_set(0, 0.5f), 1);
    ASSERT_EQ(motor_set(0, std::nanf("")), 1);
    EXPECT_EQ(last_rumble().low, 0) << "NaN is no rumble";
}

TEST_F(DarwinGameController, StoppingTheEngineOrDroppingThePlayerEndsTheRumble) {
    send(connection(true, true));
    ASSERT_EQ(motor_open(0), 1);
    ASSERT_EQ(motor_set(0, 1.0f), 1);
    ASSERT_EQ(last_rumble().low, 65535);
    probe<int (*)(int)>(linker_, "_probe_motor_drop_player")(0);
    EXPECT_EQ(last_rumble().low, 0) << "a released player stops its motor";

    ASSERT_EQ(motor_set(0, 1.0f), 1);
    ASSERT_EQ(last_rumble().low, 65535);
    const int completions = call("_probe_completions");
    motor_close(0);
    EXPECT_EQ(last_rumble().low, 0);
    EXPECT_EQ(call("_probe_completions"), completions + 1);
}

TEST_F(DarwinGameController, UnpluggingStopsTheEnginesAndTellsTheClient) {
    send(connection(true, true));
    ASSERT_EQ(motor_open(0), 1);
    ASSERT_EQ(motor_open(1), 1);
    ASSERT_EQ(motor_set(0, 1.0f), 1);
    const int stopped = call("_probe_stopped_calls");
    const std::size_t sent = g_rumbled.size();
    send(connection(false));
    EXPECT_EQ(call("_probe_stopped_calls"), stopped + 2);
    EXPECT_EQ(call("_probe_stopped_reason"), 6) << "CHHapticEngineStoppedReasonGameControllerDisconnect";
    EXPECT_EQ(g_rumbled.size(), sent) << "nothing is sent to a pad that is gone";
    EXPECT_EQ(motor_set(0, 1.0f), 0) << "the client's handler dropped the motor";
}

TEST_F(DarwinGameController, APadThatRefusesRumbleDoesNotStopTheClient) {
    send(connection(true, true));
    ASSERT_EQ(motor_open(0), 1);
    g_rumble_fails = true;
    EXPECT_EQ(motor_set(0, 1.0f), 1);
    EXPECT_EQ(motor_set(0, 0.5f), 1);
    EXPECT_EQ(g_rumbled.size(), 2U) << "each new level is still tried";
}

TEST_F(DarwinGameController, AHeldLevelIsResentBeforeSdlLetsItGo) {
    send(connection(true, true));
    ASSERT_EQ(motor_open(0), 1);
    ASSERT_EQ(motor_set(0, 1.0f), 1);
    const std::size_t sent = g_rumbled.size();
    const auto now = std::chrono::steady_clock::now();
    gc::refresh_rumble(now + std::chrono::seconds(10));
    EXPECT_EQ(g_rumbled.size(), sent) << "SDL still holds it";
    gc::refresh_rumble(now + std::chrono::seconds(31));
    ASSERT_EQ(g_rumbled.size(), sent + 1);
    EXPECT_EQ(last_rumble().low, 65535);
    gc::refresh_rumble(now + std::chrono::seconds(32));
    EXPECT_EQ(g_rumbled.size(), sent + 1) << "the hold restarted with the resend";

    ASSERT_EQ(motor_set(0, 0.0f), 1);
    const std::size_t stopped = g_rumbled.size();
    gc::refresh_rumble(now + std::chrono::seconds(120));
    EXPECT_EQ(g_rumbled.size(), stopped) << "a stopped pad is left alone";
}

TEST_F(DarwinGameController, AStopThePadRefusedIsTriedAgain) {
    send(connection(true, true));
    ASSERT_EQ(motor_open(0), 1);
    ASSERT_EQ(motor_set(0, 1.0f), 1);
    g_rumble_fails = true;
    ASSERT_EQ(motor_set(0, 0.0f), 1);
    ASSERT_EQ(last_rumble(), GamepadRumble{});
    const std::size_t tried = g_rumbled.size();
    g_rumble_fails = false;
    ASSERT_EQ(motor_set(0, 0.0f), 1);
    gc::refresh_rumble(std::chrono::steady_clock::now() + std::chrono::seconds(31));
    EXPECT_GT(g_rumbled.size(), tried) << "the refused stop is sent again";
    EXPECT_EQ(last_rumble(), GamepadRumble{});
    const std::size_t settled = g_rumbled.size();
    gc::refresh_rumble(std::chrono::steady_clock::now() + std::chrono::seconds(120));
    EXPECT_EQ(g_rumbled.size(), settled) << "once it went through, nothing more is sent";
}

TEST_F(DarwinGameController, DisconnectingRemovesTheControllerAndPostsTheNotification) {
    send(connection(true));
    const int count = call("_probe_controller_count");
    const int disconnects = call("_probe_disconnects");
    send(connection(false));
    EXPECT_EQ(call("_probe_controller_count"), count - 1);
    EXPECT_EQ(call("_probe_disconnects"), disconnects + 1);
}

}  // namespace
}  // namespace nightcap::darwin
