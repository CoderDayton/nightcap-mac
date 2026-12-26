// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/platform/sdl_events.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>
#include <variant>

#include "nightcap/platform/application.h"
#include "nightcap/platform/input/gamepad.h"

namespace nightcap::platform {
namespace {

std::atomic<bool> g_relative{false};
bool FakeMode(std::uint32_t) { return g_relative.load(); }

class SdlEventsTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen"));
        const Result<void> started = StartSdlApplication();
        ASSERT_TRUE(started) << started.error().message;
        window_ = SDL_CreateWindow("events", 640, 480, SDL_WINDOW_HIDDEN);
        ASSERT_NE(window_, nullptr) << SDL_GetError();
    }
    void TearDown() override {
        if (window_ != nullptr) SDL_DestroyWindow(window_);
        StopSdlApplication();
    }

    SDL_Event Pushed(SDL_EventType type) {
        SDL_Event event{};
        event.type = type;
        event.motion.windowID = SDL_GetWindowID(window_);
        EXPECT_TRUE(SDL_PushEvent(&event));
        SDL_Event out{};
        EXPECT_EQ(SDL_PeepEvents(&out, 1, SDL_GETEVENT, type, type), 1);
        return out;
    }

    SDL_Window* window_ = nullptr;
};

TEST_F(SdlEventsTest, ConvertsWindowEventsWithLiveSizes) {
    SDL_Event resized{};
    resized.type = SDL_EVENT_WINDOW_RESIZED;
    PlatformEvent out;
    ASSERT_TRUE(ConvertSdlEvent(window_, resized, false, &out));
    const auto* size = std::get_if<WindowResizedEvent>(&out.payload);
    ASSERT_NE(size, nullptr);
    EXPECT_EQ(size->logical_width, 640);
    EXPECT_EQ(size->logical_height, 480);
    EXPECT_GT(size->display_scale, 0.0F);
    EXPECT_EQ(out.window_id, SDL_GetWindowID(window_));
    resized.type = SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
    ASSERT_TRUE(ConvertSdlEvent(window_, resized, false, &out));
    EXPECT_EQ(std::get<WindowResizedEvent>(out.payload).change, WindowChange::kEnterFullscreen);
    EXPECT_FALSE(ConvertSdlEvent(nullptr, resized, false, &out));
    EXPECT_FALSE(ConvertSdlEvent(window_, resized, false, nullptr));
}

TEST_F(SdlEventsTest, QuitIsTheSessionAndCloseIsTheWindow) {
    SDL_Event event{};
    event.type = SDL_EVENT_QUIT;
    PlatformEvent out;
    ASSERT_TRUE(ConvertSdlEvent(window_, event, false, &out));
    EXPECT_EQ(out.window_id, 0U);
    event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    ASSERT_TRUE(ConvertSdlEvent(window_, event, false, &out));
    EXPECT_TRUE(std::holds_alternative<QuitEvent>(out.payload));
    EXPECT_NE(out.window_id, 0U);
    event.type = SDL_EVENT_WINDOW_MAXIMIZED;
    EXPECT_FALSE(ConvertSdlEvent(window_, event, false, &out));
    event.type = SDL_EVENT_AUDIO_DEVICE_ADDED;
    ASSERT_TRUE(ConvertSdlEvent(nullptr, event, false, &out));
    EXPECT_TRUE(std::holds_alternative<AudioDevicesChangedEvent>(out.payload));
    event.type = SDL_EVENT_KEYMAP_CHANGED;
    ASSERT_TRUE(ConvertSdlEvent(nullptr, event, false, &out));
    EXPECT_TRUE(std::holds_alternative<KeyboardLayoutChangedEvent>(out.payload));
}

TEST_F(SdlEventsTest, CarriesTextEditingWithItsSelection) {
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_EDITING;
    event.edit.text = "\xc2\xb4";
    event.edit.start = 1;
    event.edit.length = -1;
    PlatformEvent out;
    ASSERT_TRUE(ConvertSdlEvent(window_, event, false, &out));
    const auto& editing = std::get<TextEditingEvent>(out.payload);
    EXPECT_EQ(editing.text, "\xc2\xb4");
    EXPECT_EQ(editing.start, 1);
    EXPECT_EQ(editing.length, -1);
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.text = "\xc3\xa9";
    ASSERT_TRUE(ConvertSdlEvent(window_, event, false, &out));
    EXPECT_EQ(std::get<TextInputEvent>(out.payload).text, "\xc3\xa9");
}

TEST_F(SdlEventsTest, RelativeIsTheModeWhenSdlProducedTheEvent) {
    RelativeModeTracker tracker(&FakeMode);
    g_relative = false;
    const SDL_Event before = Pushed(SDL_EVENT_MOUSE_MOTION);
    g_relative = true;
    const SDL_Event during = Pushed(SDL_EVENT_MOUSE_BUTTON_DOWN);
    EXPECT_FALSE(tracker.RelativeFor(before)) << "produced before the mode changed";
    EXPECT_TRUE(tracker.RelativeFor(during));
    g_relative = false;
    EXPECT_TRUE(tracker.RelativeFor(during)) << "a later change does not relabel it";
    PlatformEvent out;
    ASSERT_TRUE(ConvertSdlEvent(window_, during, tracker.RelativeFor(during), &out));
    EXPECT_TRUE(std::get<MouseButtonEvent>(out.payload).relative);
    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    g_relative = true;
    EXPECT_FALSE(tracker.RelativeFor(key));
}

TEST_F(SdlEventsTest, AnUnseenEventFallsBackToTheCurrentMode) {
    RelativeModeTracker tracker(&FakeMode);
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.common.timestamp = 12345;
    g_relative = true;
    EXPECT_TRUE(tracker.RelativeFor(motion));
    g_relative = false;
    EXPECT_FALSE(tracker.RelativeFor(motion));
}

TEST_F(SdlEventsTest, WindowIconsApplyRepeatedly) {
    for (int i = 0; i < 2; ++i) {
        const Result<void> applied = ApplySdlWindowIcon(window_);
        EXPECT_TRUE(applied || applied.error().message.starts_with("SDL_SetWindowIcon failed"));
    }
    EXPECT_FALSE(ApplySdlWindowIcon(nullptr));
    EXPECT_STREQ(kApplicationId, "io.github.CoderDayton.nightcap-mac");
}

TEST_F(SdlEventsTest, RumbleFromAnotherThreadReportsAClosedGamepad) {
    std::string error;
    bool rumbled = true;
    std::thread worker([&] { rumbled = RumbleGamepad(42, GamepadRumble{1, 2, 3, 4}, &error); });
    worker.join();
    EXPECT_FALSE(rumbled);
    EXPECT_EQ(error, "the gamepad is not open");
    EXPECT_FALSE(RumbleGamepad(-1, GamepadRumble{}, &error));
}

TEST_F(SdlEventsTest, TheGamepadOwnerNeedsASinkAndStartsOnce) {
    SdlGamepadManager pads;
    EXPECT_FALSE(pads.initialize(nullptr, nullptr));
    int events = 0;
    ASSERT_TRUE(pads.initialize(&events, [](void* context, const GamepadEvent&) { ++*static_cast<int*>(context); }));
    EXPECT_FALSE(pads.initialize(&events, [](void*, const GamepadEvent&) {}));
    EXPECT_TRUE(pads.handle_event(GamepadEvent{0, GamepadConnectionEvent{0, true, {}, false}}));
    EXPECT_EQ(events, 0);
    pads.shutdown();
    EXPECT_FALSE(pads.handle_event(GamepadEvent{0, GamepadAxisEvent{1, 0, 0}}));
}

GamepadFamily FamilyOfVirtualPad(std::uint16_t vendor, std::uint16_t product) {
    SdlGamepadManager pads;
    GamepadFamily family = GamepadFamily::kUnknown;
    const auto sink = [](void* context, const GamepadEvent& event) {
        const auto* connection = std::get_if<GamepadConnectionEvent>(&event.payload);
        if (connection != nullptr && connection->connected)
            *static_cast<GamepadFamily*>(context) = connection->descriptor.family;
    };
    EXPECT_TRUE(pads.initialize(&family, sink));
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = vendor;
    desc.product_id = product;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Virtual Pad";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    EXPECT_NE(id, 0U) << SDL_GetError();
    pads.handle_event(GamepadEvent{0, GamepadConnectionEvent{id, true, {}, false}});
    pads.shutdown();
    SDL_DetachVirtualJoystick(id);
    return family;
}

TEST_F(SdlEventsTest, SwitchControllersAreTheirOwnFamily) {
    EXPECT_EQ(FamilyOfVirtualPad(0x057e, 0x2009), GamepadFamily::kNintendoSwitch) << "Switch Pro Controller";
    EXPECT_EQ(FamilyOfVirtualPad(0x057e, 0x2008), GamepadFamily::kNintendoSwitch) << "Joy-Con pair";
    EXPECT_EQ(FamilyOfVirtualPad(0x045e, 0x02ea), GamepadFamily::kXbox) << "Xbox One controller";
}

}
}
