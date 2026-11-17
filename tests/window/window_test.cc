// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "window/window.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>
#include <stdlib.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>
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

  ASSERT_TRUE(ConfigureWindowStatePersistence(state_file));
  ASSERT_TRUE(Init(900, 500, "Roblox"));
  const Result<void> late = ConfigureWindowStatePersistence(state_file);
  ASSERT_FALSE(late);
  EXPECT_NE(late.error().message.find("Init"), std::string::npos);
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
  ASSERT_TRUE(ConfigureWindowStatePersistence(state_file));
  ASSERT_TRUE(Init(700, 400, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  int width = 0, height = 0;
  Size(game, &width, &height);
  EXPECT_EQ(width, 700);
  EXPECT_EQ(height, 400);
}

TEST_F(WindowHostTest, ReportsEventsWithTheirWindowAndStopsOnQuit) {
  ASSERT_TRUE(ConfigureWindowStatePersistence(directory_ / "window-state.json"));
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

TEST_F(WindowHostTest, LookupsFromAnotherThreadSurviveWindowChurn) {
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  ASSERT_NE(game, 0U);
  std::atomic<bool> stop{false};
  std::atomic<bool> game_seen{true};
  std::thread reader([&] {
    while (!stop.load()) {
      if (GameWindow() != game || FindWindow(game) == nullptr) game_seen.store(false);
      (void)FindWindow(game + 1);
    }
  });
  for (int i = 0; i < 50; ++i) {
    const std::uint32_t other = CreateWindow(Plain(64, 64));
    ASSERT_NE(other, 0U);
    DestroyWindow(other);
  }
  stop.store(true);
  reader.join();
  EXPECT_TRUE(game_seen.load());
}

TEST_F(WindowHostTest, APresentedFrameShowsTheRequestedGameWindowOnTheNextPump) {
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  ASSERT_NE(game, 0U);
  ShowWindow(game, true);
  EXPECT_FALSE(HasPresentedFrame());
  ASSERT_TRUE(NotePresented(game));
  EXPECT_TRUE(HasPresentedFrame());
  EXPECT_NE(SDL_GetWindowFlags(FindWindow(game)) & SDL_WINDOW_HIDDEN, 0U);
  (void)Pump();
  EXPECT_EQ(SDL_GetWindowFlags(FindWindow(game)) & SDL_WINDOW_HIDDEN, 0U);
}

TEST_F(WindowHostTest, F11NeverReachesTheObserver) {
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  ASSERT_NE(game, 0U);
  (void)Pump();
  for (const std::uint32_t type : {SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP}) {
    SDL_Event key{};
    key.type = type;
    key.key.windowID = game;
    key.key.scancode = SDL_SCANCODE_F11;
    key.key.down = type == SDL_EVENT_KEY_DOWN;
    ASSERT_TRUE(SDL_PushEvent(&key));
  }
  for (const platform::PlatformEvent& event : Pump()) {
    EXPECT_FALSE(std::holds_alternative<platform::KeyEvent>(event.payload));
  }
}

TEST_F(WindowHostTest, MotionThenAButtonDeliversOneMergedMotionFirst) {
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  ASSERT_NE(game, 0U);
  (void)Pump();
  for (const float dx : {2.0F, 3.0F}) {
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = game;
    motion.motion.xrel = dx;
    ASSERT_TRUE(SDL_PushEvent(&motion));
  }
  SDL_Event button{};
  button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  button.button.windowID = game;
  button.button.button = SDL_BUTTON_LEFT;
  button.button.down = true;
  ASSERT_TRUE(SDL_PushEvent(&button));

  const std::vector<platform::PlatformEvent> events = Pump();
  ASSERT_EQ(events.size(), 2U);
  const auto* motion = std::get_if<platform::MouseMotionEvent>(&events[0].payload);
  ASSERT_NE(motion, nullptr);
  EXPECT_FLOAT_EQ(motion->delta_x, 5.0F);
  EXPECT_TRUE(std::holds_alternative<platform::MouseButtonEvent>(events[1].payload));
}

TEST_F(WindowHostTest, WakeEndsAWaitEarlyAndReachesNoObserver) {
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  ASSERT_NE(CreateWindow(Plain(640, 480)), 0U);
  (void)Pump();
  std::thread waker([] {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Wake();
  });
  const auto start = std::chrono::steady_clock::now();
  WaitEvents(1000);
  const auto waited = std::chrono::steady_clock::now() - start;
  waker.join();
  EXPECT_LT(waited, std::chrono::milliseconds(500));
  EXPECT_TRUE(Pump().empty());
}

TEST_F(WindowHostTest, ARecreatedGameWindowWaitsForItsOwnFrameAndKeepsSaving) {
  const std::filesystem::path state_file = directory_ / "window-state.json";
  ASSERT_TRUE(ConfigureWindowStatePersistence(state_file));
  ASSERT_TRUE(Init(900, 500, "Roblox"));
  const std::uint32_t first = CreateWindow(Plain(640, 480));
  ASSERT_NE(first, 0U);
  ASSERT_TRUE(NotePresented(first));
  DestroyWindow(first);
  EXPECT_FALSE(HasPresentedFrame());

  const std::uint32_t second = CreateWindow(Plain(640, 480));
  ASSERT_NE(second, 0U);
  EXPECT_EQ(GameWindow(), second);
  ShowWindow(second, true);
  (void)Pump();
  EXPECT_NE(SDL_GetWindowFlags(FindWindow(second)) & SDL_WINDOW_HIDDEN, 0U);
  ASSERT_TRUE(NotePresented(second));
  (void)Pump();
  EXPECT_EQ(SDL_GetWindowFlags(FindWindow(second)) & SDL_WINDOW_HIDDEN, 0U);

  ASSERT_TRUE(SDL_SetWindowSize(FindWindow(second), 820, 460));
  Shutdown();
  const WindowStateLoadResult stored = LoadWindowState(state_file);
  ASSERT_TRUE(stored.found);
  EXPECT_EQ(stored.state.width, 820);
  EXPECT_EQ(stored.state.height, 460);
}

TEST_F(WindowHostTest, IgnoringCloseStillLetsOtherWindowsClose) {
  ASSERT_EQ(setenv("NIGHTCAP_IGNORE_WINDOW_CLOSE", "1", 1), 0);
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  unsetenv("NIGHTCAP_IGNORE_WINDOW_CLOSE");
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  const std::uint32_t dialog = CreateWindow(Plain(320, 200));
  (void)Pump();
  for (const std::uint32_t window : {game, dialog}) {
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = window;
    ASSERT_TRUE(SDL_PushEvent(&close));
  }
  SDL_Event quit{};
  quit.type = SDL_EVENT_QUIT;
  ASSERT_TRUE(SDL_PushEvent(&quit));
  bool running = false;
  std::vector<std::uint32_t> closed;
  for (const platform::PlatformEvent& event : Pump(&running)) {
    if (std::holds_alternative<platform::QuitEvent>(event.payload)) closed.push_back(event.window_id);
  }
  EXPECT_TRUE(running);
  EXPECT_EQ(closed, std::vector<std::uint32_t>{dialog});
}

TEST_F(WindowHostTest, AutoExitQuitsAfterTheFirstPresentWithoutWritingState) {
  const std::filesystem::path state_file = directory_ / "window-state.json";
  ASSERT_EQ(setenv("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS", "1", 1), 0);
  ASSERT_TRUE(ConfigureWindowStatePersistence(state_file));
  ASSERT_TRUE(Init(640, 480, "Roblox"));
  unsetenv("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS");
  const std::uint32_t game = CreateWindow(Plain(640, 480));
  ASSERT_NE(game, 0U);
  ASSERT_TRUE(NotePresented(game));
  bool running = true;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
  while (running && std::chrono::steady_clock::now() < deadline) {
    (void)Pump(&running);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  EXPECT_FALSE(running);
  Shutdown();
  EXPECT_FALSE(std::filesystem::exists(state_file));
}

}
}
