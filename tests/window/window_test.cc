// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "window/window.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>
#include <stdlib.h>

#include <filesystem>
#include <variant>
#include <vector>

#include "window/state_store.h"

namespace nightcap::window {
namespace {

// The offscreen driver gives real windows without a display.
class WindowHostTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen"));
    char pattern[] = "/tmp/nightcap_window_host_XXXXXX";
    ASSERT_NE(mkdtemp(pattern), nullptr);
    directory_ = pattern;
  }

  void TearDown() override {
    Shutdown();
    std::error_code error;
    std::filesystem::remove_all(directory_, error);
  }

  static WindowOptions Plain(int width, int height) {
    WindowOptions options;
    options.title = "client";
    options.width = width;
    options.height = height;
    options.surface = Surface::kNone;
    return options;
  }

  static void Size(std::uint32_t window, int* width, int* height) {
    ASSERT_TRUE(SDL_GetWindowSize(FindWindow(window), width, height));
  }

  std::vector<platform::PlatformEvent> Pump(bool* running = nullptr) {
    std::vector<platform::PlatformEvent> events;
    EXPECT_TRUE(SetPlatformEventObserver(
        [](void* context, const platform::PlatformEvent& event) {
          static_cast<std::vector<platform::PlatformEvent>*>(context)->push_back(event);
        },
        &events));
    const bool result = PumpEvents();
    ClearPlatformEventObserver();
    if (running != nullptr) *running = result;
    return events;
  }

  std::filesystem::path directory_;
};

TEST_F(WindowHostTest, CreatesNoWindowBeforeInit) {
  EXPECT_FALSE(IsInitialised());
  EXPECT_EQ(CreateWindow(Plain(640, 480)), 0U);
  EXPECT_EQ(GameWindow(), 0U);
}

TEST_F(WindowHostTest, TheFirstClientWindowIsTheGameWindowAtTheConfiguredSize) {
  ASSERT_TRUE(Init(900, 500, "Configured"));
  WindowOptions scratch = Plain(64, 64);
  scratch.scratch = true;
  const std::uint32_t hidden = CreateWindow(scratch);
  ASSERT_NE(hidden, 0U);
  EXPECT_EQ(GameWindow(), 0U);

  const std::uint32_t game = CreateWindow(Plain(640, 480));
  ASSERT_NE(game, 0U);
  EXPECT_EQ(GameWindow(), game);
  int width = 0, height = 0;
  Size(game, &width, &height);
  EXPECT_EQ(width, 900);
  EXPECT_EQ(height, 500);
  EXPECT_STREQ(SDL_GetWindowTitle(FindWindow(game)), "Configured");

  const std::uint32_t other = CreateWindow(Plain(320, 200));
  ASSERT_NE(other, 0U);
  EXPECT_EQ(GameWindow(), game);
  Size(other, &width, &height);
  EXPECT_EQ(width, 320);
  EXPECT_EQ(height, 200);
  EXPECT_STREQ(SDL_GetWindowTitle(FindWindow(other)), "client");

  DestroyWindow(game);
  EXPECT_EQ(GameWindow(), 0U);
  EXPECT_EQ(FindWindow(game), nullptr);
}

TEST_F(WindowHostTest, TheGameWindowStaysHiddenUntilAFrame) {
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  ASSERT_NE(game, 0U);
  ShowWindow(game, true);
  EXPECT_NE(SDL_GetWindowFlags(FindWindow(game)) & SDL_WINDOW_HIDDEN, 0U);
  EXPECT_FALSE(HasPresentedFrame());

  const std::uint32_t other = CreateWindow(Plain(320, 200));
  ShowWindow(other, true);
  EXPECT_EQ(SDL_GetWindowFlags(FindWindow(other)) & SDL_WINDOW_HIDDEN, 0U);
}

TEST_F(WindowHostTest, RestoresAndSavesTheGameWindowGeometry) {
  const std::filesystem::path state_file = directory_ / "window-state.json";
  PersistedWindowState saved;
  saved.width = 1000;
  saved.height = 600;
  saved.configured_width = 900;
  saved.configured_height = 500;
  saved.has_configured_size = true;
  ASSERT_TRUE(StoreWindowState(state_file, saved).ok());

  ASSERT_TRUE(ConfigureWindowStatePersistence(state_file).ok());
  ASSERT_TRUE(Init(900, 500, "Roblox"));
  EXPECT_EQ(ConfigureWindowStatePersistence(state_file).code(), StatusCode::kFailedPrecondition);
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  ASSERT_NE(game, 0U);
  int width = 0, height = 0;
  Size(game, &width, &height);
  EXPECT_EQ(width, 1000);
  EXPECT_EQ(height, 600);

  ASSERT_TRUE(SDL_SetWindowSize(FindWindow(game), 800, 450));
  Shutdown();
  const WindowStateLoadResult stored = LoadWindowState(state_file);
  ASSERT_TRUE(stored) << stored.status.message();
  ASSERT_TRUE(stored.found);
  EXPECT_EQ(stored.state.width, 800);
  EXPECT_EQ(stored.state.height, 450);
  EXPECT_EQ(stored.state.configured_width, 900);
}

TEST_F(WindowHostTest, AChangedConfiguredSizeReplacesTheSavedOne) {
  const std::filesystem::path state_file = directory_ / "window-state.json";
  PersistedWindowState saved;
  saved.width = 1000;
  saved.height = 600;
  saved.configured_width = 900;
  saved.configured_height = 500;
  saved.has_configured_size = true;
  ASSERT_TRUE(StoreWindowState(state_file, saved).ok());
  ASSERT_TRUE(ConfigureWindowStatePersistence(state_file).ok());
  ASSERT_TRUE(Init(700, 400, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  int width = 0, height = 0;
  Size(game, &width, &height);
  EXPECT_EQ(width, 700);
  EXPECT_EQ(height, 400);
}

TEST_F(WindowHostTest, ReportsEventsWithTheirWindowAndStopsOnQuit) {
  ASSERT_TRUE(ConfigureWindowStatePersistence(directory_ / "window-state.json").ok());
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  const std::uint32_t other = CreateWindow(Plain(320, 200));
  ASSERT_NE(other, 0U);
  (void)Pump();

  SDL_Event close{};
  close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
  close.window.windowID = other;
  ASSERT_TRUE(SDL_PushEvent(&close));
  SDL_Event moved{};
  moved.type = SDL_EVENT_WINDOW_MOVED;
  moved.window.windowID = game;
  moved.window.data1 = 30;
  moved.window.data2 = 40;
  ASSERT_TRUE(SDL_PushEvent(&moved));

  bool running = false;
  std::vector<platform::PlatformEvent> events = Pump(&running);
  EXPECT_TRUE(running);
  bool closed = false, saw_move = false;
  for (const platform::PlatformEvent& event : events) {
    if (std::holds_alternative<platform::QuitEvent>(event.payload)) {
      closed = true;
      EXPECT_EQ(event.window_id, other);
    }
    if (const auto* move = std::get_if<platform::WindowMovedEvent>(&event.payload)) {
      saw_move = true;
      EXPECT_EQ(event.window_id, game);
      EXPECT_EQ(move->x, 30);
      EXPECT_EQ(move->y, 40);
    }
  }
  EXPECT_TRUE(closed);
  EXPECT_TRUE(saw_move);

  SDL_Event quit{};
  quit.type = SDL_EVENT_QUIT;
  ASSERT_TRUE(SDL_PushEvent(&quit));
  events = Pump(&running);
  EXPECT_FALSE(running);
  EXPECT_TRUE(LoadWindowState(directory_ / "window-state.json").found);
  ASSERT_FALSE(events.empty());
  EXPECT_TRUE(std::holds_alternative<platform::QuitEvent>(events.back().payload));
  EXPECT_EQ(events.back().window_id, 0U);
}

TEST_F(WindowHostTest, MergesMotionPerWindow) {
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  const std::uint32_t other = CreateWindow(Plain(320, 200));
  (void)Pump();

  const auto push_motion = [](std::uint32_t window, float x, float dx) {
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = window;
    motion.motion.x = x;
    motion.motion.xrel = dx;
    ASSERT_TRUE(SDL_PushEvent(&motion));
  };
  push_motion(game, 10, 2);
  push_motion(game, 14, 4);
  push_motion(other, 5, 1);

  std::vector<platform::PlatformEvent> motions;
  for (const platform::PlatformEvent& event : Pump()) {
    if (std::holds_alternative<platform::MouseMotionEvent>(event.payload)) motions.push_back(event);
  }
  ASSERT_EQ(motions.size(), 2U);
  EXPECT_EQ(motions[0].window_id, game);
  EXPECT_FLOAT_EQ(std::get<platform::MouseMotionEvent>(motions[0].payload).x, 14);
  EXPECT_FLOAT_EQ(std::get<platform::MouseMotionEvent>(motions[0].payload).delta_x, 6);
  EXPECT_EQ(motions[1].window_id, other);
}

}  // namespace
}  // namespace nightcap::window
