// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <memory>
#include <variant>

#include "nightcap/platform/application.h"
#include "nightcap/platform/events.h"
#include "nightcap/platform/platform_runtime.h"

namespace nightcap::platform {
namespace {

// The offscreen driver gives real windows without a display.
class SdlPlatformTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen"));
    runtime_ = CreateSdlPlatformRuntime();
    WindowOptions options;
    options.width = 320;
    options.height = 200;
    options.require_native_window = false;
    const Status status = runtime_->Initialize(options);
    ASSERT_TRUE(status) << status.message();
    window_ = static_cast<SDL_Window*>(runtime_->GetNativeWindow().backend_window);
    ASSERT_NE(window_, nullptr);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
  }

  void TearDown() override { runtime_.reset(); }

  std::unique_ptr<PlatformRuntime> runtime_;
  SDL_Window* window_ = nullptr;
};

TEST_F(SdlPlatformTest, RefusesASecondInitializeAndBadOptions) {
  EXPECT_EQ(runtime_->Initialize({}).code(), StatusCode::kFailedPrecondition);
  auto other = CreateSdlPlatformRuntime();
  WindowOptions empty_title;
  empty_title.title.clear();
  EXPECT_EQ(other->Initialize(empty_title).code(), StatusCode::kInvalidArgument);
  WindowOptions no_size;
  no_size.width = 0;
  EXPECT_EQ(other->Initialize(no_size).code(), StatusCode::kInvalidArgument);
}

TEST_F(SdlPlatformTest, SetsTheAppIdentity) {
  EXPECT_STREQ(SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_IDENTIFIER_STRING), kApplicationId);
  EXPECT_STREQ(SDL_GetAppMetadataProperty(SDL_PROP_APP_METADATA_TYPE_STRING), "game");
  // Offscreen windows take no icon; failing only at SDL_SetWindowIcon means
  // the embedded PNG decoded.
  const Status icon = ApplySdlWindowIcon(window_);
  EXPECT_TRUE(icon || icon.message().starts_with("SDL_SetWindowIcon failed")) << icon.message();
  EXPECT_EQ(ApplySdlWindowIcon(nullptr).code(), StatusCode::kInvalidArgument);
}

TEST_F(SdlPlatformTest, PollsKeysAndSkipsUnsupportedEvents) {
  SDL_Event unsupported{};
  unsupported.type = SDL_EVENT_USER;
  ASSERT_TRUE(SDL_PushEvent(&unsupported));
  SDL_Event key{};
  key.type = SDL_EVENT_KEY_DOWN;
  key.key.down = true;
  key.key.scancode = SDL_SCANCODE_W;
  key.key.key = SDLK_W;
  key.key.mod = SDL_KMOD_LSHIFT;
  ASSERT_TRUE(SDL_PushEvent(&key));

  PlatformEvent event;
  bool has_event = false;
  ASSERT_TRUE(runtime_->PollEvent(&event, &has_event));
  ASSERT_TRUE(has_event);
  const auto* converted = std::get_if<KeyEvent>(&event.payload);
  ASSERT_NE(converted, nullptr);
  EXPECT_TRUE(converted->pressed);
  EXPECT_EQ(converted->scancode, static_cast<std::uint32_t>(SDL_SCANCODE_W));
  EXPECT_EQ(converted->modifiers, static_cast<std::uint32_t>(SDL_KMOD_LSHIFT));

  ASSERT_TRUE(runtime_->PollEvent(&event, &has_event));
  EXPECT_FALSE(has_event);
}

TEST_F(SdlPlatformTest, ResizeReportsLogicalAndPixelSizes) {
  SDL_Event resized{};
  resized.type = SDL_EVENT_WINDOW_RESIZED;
  PlatformEvent event;
  ASSERT_TRUE(ConvertSdlEvent(window_, resized, &event));
  const auto* size = std::get_if<WindowResizedEvent>(&event.payload);
  ASSERT_NE(size, nullptr);
  EXPECT_EQ(size->logical_width, 320);
  EXPECT_EQ(size->logical_height, 200);
  EXPECT_GT(size->pixel_width, 0);
  EXPECT_GT(size->display_scale, 0.0F);
}

TEST_F(SdlPlatformTest, ConvertsCloseAndGamepadEvents) {
  PlatformEvent event;
  SDL_Event close{};
  close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
  ASSERT_TRUE(ConvertSdlEvent(window_, close, &event));
  EXPECT_TRUE(std::holds_alternative<QuitEvent>(event.payload));

  SDL_Event button{};
  button.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  button.gbutton.which = 7;
  button.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
  button.gbutton.down = true;
  ASSERT_TRUE(ConvertSdlEvent(window_, button, &event));
  const auto* pad = std::get_if<GamepadButtonEvent>(&event.payload);
  ASSERT_NE(pad, nullptr);
  EXPECT_EQ(pad->instance_id, 7);
  EXPECT_TRUE(pad->pressed);

  EXPECT_FALSE(ConvertSdlEvent(nullptr, close, &event));
  EXPECT_FALSE(ConvertSdlEvent(window_, close, nullptr));
}

TEST_F(SdlPlatformTest, WindowEventsCarryTheirWindowAndSessionEventsNone) {
  PlatformEvent event;
  SDL_Event close{};
  close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
  ASSERT_TRUE(ConvertSdlEvent(window_, close, &event));
  EXPECT_EQ(event.window_id, SDL_GetWindowID(window_));

  SDL_Event quit{};
  quit.type = SDL_EVENT_QUIT;
  ASSERT_TRUE(ConvertSdlEvent(window_, quit, &event));
  EXPECT_EQ(event.window_id, 0U);
  ASSERT_TRUE(ConvertSdlEvent(nullptr, quit, &event));
  EXPECT_TRUE(std::holds_alternative<QuitEvent>(event.payload));

  SDL_Event audio{};
  audio.type = SDL_EVENT_AUDIO_DEVICE_ADDED;
  ASSERT_TRUE(ConvertSdlEvent(nullptr, audio, &event));
  EXPECT_TRUE(std::holds_alternative<AudioDevicesChangedEvent>(event.payload));
}

TEST_F(SdlPlatformTest, ConvertsMoveMinimizeAndFullscreenChanges) {
  PlatformEvent event;
  SDL_Event moved{};
  moved.type = SDL_EVENT_WINDOW_MOVED;
  moved.window.data1 = 12;
  moved.window.data2 = 34;
  ASSERT_TRUE(ConvertSdlEvent(window_, moved, &event));
  const auto* position = std::get_if<WindowMovedEvent>(&event.payload);
  ASSERT_NE(position, nullptr);
  EXPECT_EQ(position->x, 12);
  EXPECT_EQ(position->y, 34);

  SDL_Event state{};
  state.type = SDL_EVENT_WINDOW_MINIMIZED;
  ASSERT_TRUE(ConvertSdlEvent(window_, state, &event));
  EXPECT_TRUE(std::get<WindowMinimizedEvent>(event.payload).minimized);
  state.type = SDL_EVENT_WINDOW_RESTORED;
  ASSERT_TRUE(ConvertSdlEvent(window_, state, &event));
  EXPECT_FALSE(std::get<WindowMinimizedEvent>(event.payload).minimized);

  state.type = SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
  ASSERT_TRUE(ConvertSdlEvent(window_, state, &event));
  EXPECT_EQ(std::get<WindowResizedEvent>(event.payload).change, WindowChange::kEnterFullscreen);
  state.type = SDL_EVENT_WINDOW_RESIZED;
  ASSERT_TRUE(ConvertSdlEvent(window_, state, &event));
  EXPECT_EQ(std::get<WindowResizedEvent>(event.payload).change, WindowChange::kResized);
}

TEST_F(SdlPlatformTest, CallsFailBeforeInitialize) {
  auto idle = CreateSdlPlatformRuntime();
  PlatformEvent event;
  bool has_event = true;
  EXPECT_EQ(idle->PollEvent(&event, &has_event).code(), StatusCode::kFailedPrecondition);
  EXPECT_EQ(idle->ShowWindow().code(), StatusCode::kFailedPrecondition);
  EXPECT_EQ(idle->SetTextInputEnabled(true).code(), StatusCode::kFailedPrecondition);
  EXPECT_FALSE(idle->GetNativeWindow().HasPlatformHandle());
}

}  // namespace
}  // namespace nightcap::platform
