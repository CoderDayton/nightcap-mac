// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/window.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>
#include <stdlib.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

#include "nightcap/overlay/editor.h"
#include "nightcap/overlay/input/feed.h"
#include "window/state_store.h"

namespace nightcap::window {
namespace {

// The offscreen driver gives real windows without a display.
class WindowHostTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "offscreen", SDL_HINT_OVERRIDE));
        char pattern[] = "/tmp/nightcap_window_host_XXXXXX";
        ASSERT_NE(mkdtemp(pattern), nullptr);
        directory_ = pattern;
    }

    void TearDown() override {
        host::Stop();
        // An override outlives the test; later tests in this binary choose their own driver.
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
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
        ASSERT_TRUE(SDL_GetWindowSize(host::SdlWindowOf(window), width, height));
    }

    std::vector<platform::PlatformEvent> Pump(bool* running = nullptr) {
        std::vector<platform::PlatformEvent> events;
        EXPECT_TRUE(host::HookEvents(EventHook{
            [](void* context, const platform::PlatformEvent& event) {
                static_cast<std::vector<platform::PlatformEvent>*>(context)->push_back(event);
            },
            &events}));
        const bool result = host::DispatchEvents();
        host::HookEvents(std::nullopt);
        if (running != nullptr) *running = result;
        return events;
    }

    std::filesystem::path directory_;
};

TEST_F(WindowHostTest, CreatesNoWindowBeforeInit) {
    EXPECT_FALSE(host::Running());
    EXPECT_EQ(host::OpenWindow(Plain(640, 480)), 0U);
    EXPECT_EQ(host::GameWindowId(), 0U);
}

// The offscreen driver has no popups.
TEST_F(WindowHostTest, APopupThatCannotOpenLeavesTheGameWindowAlone) {
    ASSERT_TRUE(host::Start(900, 500, "Configured"));
    WindowOptions popup = Plain(64, 64);
    popup.popup = Popup::kMenu;
    EXPECT_EQ(host::OpenWindow(popup), 0U);
    EXPECT_EQ(host::GameWindowId(), 0U);
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    popup.parent = game;
    EXPECT_EQ(host::OpenWindow(popup), 0U);
    EXPECT_EQ(host::GameWindowId(), game);
}

TEST_F(WindowHostTest, TheFirstClientWindowIsTheGameWindowAtTheConfiguredSize) {
    ASSERT_TRUE(host::Start(900, 500, "Configured"));
    WindowOptions scratch = Plain(64, 64);
    scratch.scratch = true;
    const std::uint32_t hidden = host::OpenWindow(scratch);
    ASSERT_NE(hidden, 0U);
    EXPECT_EQ(host::GameWindowId(), 0U);

    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    EXPECT_EQ(host::GameWindowId(), game);
    int width = 0, height = 0;
    Size(game, &width, &height);
    EXPECT_EQ(width, 900);
    EXPECT_EQ(height, 500);
    EXPECT_STREQ(SDL_GetWindowTitle(host::SdlWindowOf(game)), "Configured");

    const std::uint32_t other = host::OpenWindow(Plain(320, 200));
    ASSERT_NE(other, 0U);
    EXPECT_EQ(host::GameWindowId(), game);
    Size(other, &width, &height);
    EXPECT_EQ(width, 320);
    EXPECT_EQ(height, 200);
    EXPECT_STREQ(SDL_GetWindowTitle(host::SdlWindowOf(other)), "client");

    host::CloseWindow(game);
    EXPECT_EQ(host::GameWindowId(), 0U);
    EXPECT_EQ(host::SdlWindowOf(game), nullptr);
}

TEST_F(WindowHostTest, ANewTitleFromAnotherThreadReachesTheGameWindowOnTheNextPump) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    const std::uint32_t other = host::OpenWindow(Plain(320, 200));
    std::thread([] { host::SetGameTitle("Renamed"); }).join();
    Pump();
    EXPECT_STREQ(SDL_GetWindowTitle(host::SdlWindowOf(game)), "Renamed");
    EXPECT_STREQ(SDL_GetWindowTitle(host::SdlWindowOf(other)), "client");

    host::CloseWindow(game);
    const std::uint32_t again = host::OpenWindow(Plain(640, 480));
    ASSERT_EQ(host::GameWindowId(), again);
    EXPECT_STREQ(SDL_GetWindowTitle(host::SdlWindowOf(again)), "Renamed");

    std::thread([] { host::SetGameTitle(""); }).join();
    // A pump right after another may skip the OS queue, where the title waits.
    for (int i = 0; i < 50 && std::string_view(SDL_GetWindowTitle(host::SdlWindowOf(again))) != "Roblox"; ++i) {
        SDL_Delay(10);
        Pump();
    }
    EXPECT_STREQ(SDL_GetWindowTitle(host::SdlWindowOf(again)), "Roblox");
}

// The grab policy drives the cursor over the game window only.
TEST_F(WindowHostTest, TheClientsCursorShowsOverAWindowThatIsNotTheGame) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    ASSERT_NE(host::OpenWindow(Plain(64, 48)), 0U);
    SDL_Window* const editor = host::SdlWindowOf(host::OpenWindow(Plain(640, 480)));
    ASSERT_NE(editor, nullptr);
    SDL_ShowWindow(editor);
    SDL_WarpMouseInWindow(editor, 10, 10);
    Pump();
    ASSERT_EQ(SDL_GetMouseFocus(), editor);
    const SDL_Cursor* const before = SDL_GetCursor();

    auto image = std::make_shared<CursorImage>();
    image->width = image->height = 8;
    image->rgba.assign(8 * 8 * 4, 0xff);
    host::ShowRobloxCursor(CursorShape::kCustom, image);
    EXPECT_NE(SDL_GetCursor(), before);
}

// Studio locks the mouse while the camera turns, and none of its windows is the game's.
TEST_F(WindowHostTest, TheClientsMouseLockHoldsAWindowThatIsNotTheGame) {
    // The offscreen driver has no relative mode.
    ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    WindowOptions studio = Plain(64, 48);
    studio.may_be_game = false;
    const std::uint32_t splash = host::OpenWindow(studio);
    ASSERT_NE(splash, 0U);
    static bool locked;
    locked = false;
    ASSERT_TRUE(host::HookMouseLock(MouseLockHook{
        [](void*, MouseLock* lock) {
            lock->current_position = locked;
            lock->any_window = true;
            return true;
        },
        this}));
    studio.width = 640, studio.height = 480;
    const std::uint32_t id = host::OpenWindow(studio);
    SDL_Window* const editor = host::SdlWindowOf(id);
    ASSERT_NE(editor, nullptr);
    ASSERT_EQ(host::GameWindowId(), 0U);
    host::CloseWindow(splash);
    SDL_ShowWindow(editor);
    SDL_RaiseWindow(editor);
    SDL_WarpMouseInWindow(editor, 40, 30);
    Pump();
    ASSERT_EQ(SDL_GetKeyboardFocus(), editor);
    ASSERT_EQ(SDL_GetMouseFocus(), editor);
    EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(editor));

    locked = true;
    Pump();
    EXPECT_TRUE(SDL_GetWindowRelativeMouseMode(editor));
    for (const platform::PlatformEvent& event : Pump()) {
        EXPECT_FALSE(std::holds_alternative<platform::MouseMotionEvent>(event.payload)) << "holding still is no motion";
    }

    locked = false;
    Pump();
    EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(editor));
    float x = 0, y = 0;
    SDL_GetMouseState(&x, &y);
    EXPECT_EQ(x, 40);
    EXPECT_EQ(y, 30);

    locked = true;
    Pump();
    ASSERT_TRUE(SDL_GetWindowRelativeMouseMode(editor));
    host::CloseWindow(id);
    Pump();
    host::HookMouseLock(std::nullopt);
}

TEST_F(WindowHostTest, TheGameWindowStaysHiddenUntilAFrame) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    host::RevealWindow(game, true);
    EXPECT_NE(SDL_GetWindowFlags(host::SdlWindowOf(game)) & SDL_WINDOW_HIDDEN, 0U);
    EXPECT_FALSE(host::AnyFramePresented());

    const std::uint32_t other = host::OpenWindow(Plain(320, 200));
    host::RevealWindow(other, true);
    EXPECT_EQ(SDL_GetWindowFlags(host::SdlWindowOf(other)) & SDL_WINDOW_HIDDEN, 0U);
}

TEST_F(WindowHostTest, RestoresAndSavesTheGameWindowGeometry) {
    const std::filesystem::path state_file = directory_ / "window-state.json";
    WindowPlacement saved;
    saved.size = PixelSize{1000, 600};
    saved.sized_for = PixelSize{900, 500};
    ASSERT_TRUE(StorePlacement(state_file, saved).has_value());

    ASSERT_TRUE(host::PersistPlacement(state_file));
    ASSERT_TRUE(host::Start(900, 500, "Roblox"));
    const Result<void> late = host::PersistPlacement(state_file);
    ASSERT_FALSE(late);
    EXPECT_NE(late.error().message.find("Start"), std::string::npos);
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    int width = 0, height = 0;
    Size(game, &width, &height);
    EXPECT_EQ(width, 1000);
    EXPECT_EQ(height, 600);

    ASSERT_TRUE(SDL_SetWindowSize(host::SdlWindowOf(game), 800, 450));
    host::Stop();
    const auto stored = LoadPlacement(state_file);
    ASSERT_TRUE(stored) << stored.error().message;
    ASSERT_TRUE(*stored);
    EXPECT_EQ((*stored)->size, (PixelSize{800, 450}));
    EXPECT_EQ((*stored)->sized_for, (PixelSize{900, 500}));
}

TEST_F(WindowHostTest, AChangedConfiguredSizeReplacesTheSavedOne) {
    const std::filesystem::path state_file = directory_ / "window-state.json";
    WindowPlacement saved;
    saved.size = PixelSize{1000, 600};
    saved.sized_for = PixelSize{900, 500};
    ASSERT_TRUE(StorePlacement(state_file, saved).has_value());
    ASSERT_TRUE(host::PersistPlacement(state_file));
    ASSERT_TRUE(host::Start(700, 400, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    int width = 0, height = 0;
    Size(game, &width, &height);
    EXPECT_EQ(width, 700);
    EXPECT_EQ(height, 400);
}

TEST_F(WindowHostTest, ReportsEventsWithTheirWindowAndStopsOnQuit) {
    ASSERT_TRUE(host::PersistPlacement(directory_ / "window-state.json"));
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    const std::uint32_t other = host::OpenWindow(Plain(320, 200));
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
    const auto found = LoadPlacement(directory_ / "window-state.json");
    EXPECT_TRUE(found && *found);
    ASSERT_FALSE(events.empty());
    EXPECT_TRUE(std::holds_alternative<platform::QuitEvent>(events.back().payload));
    EXPECT_EQ(events.back().window_id, 0U);
}

TEST_F(WindowHostTest, MergesMotionPerWindow) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    const std::uint32_t other = host::OpenWindow(Plain(320, 200));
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
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    std::atomic<bool> stop{false};
    std::atomic<bool> game_seen{true};
    std::thread reader([&] {
        while (!stop.load()) {
            if (host::GameWindowId() != game || host::SdlWindowOf(game) == nullptr) game_seen.store(false);
            (void)host::SdlWindowOf(game + 1);
        }
    });
    for (int i = 0; i < 50; ++i) {
        const std::uint32_t other = host::OpenWindow(Plain(64, 64));
        ASSERT_NE(other, 0U);
        host::CloseWindow(other);
    }
    stop.store(true);
    reader.join();
    EXPECT_TRUE(game_seen.load());
}

TEST_F(WindowHostTest, APresentedFrameShowsTheRequestedGameWindowOnTheNextPump) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    host::RevealWindow(game, true);
    EXPECT_FALSE(host::AnyFramePresented());
    ASSERT_TRUE(host::CountPresent(game));
    EXPECT_TRUE(host::AnyFramePresented());
    EXPECT_NE(SDL_GetWindowFlags(host::SdlWindowOf(game)) & SDL_WINDOW_HIDDEN, 0U);
    (void)Pump();
    EXPECT_EQ(SDL_GetWindowFlags(host::SdlWindowOf(game)) & SDL_WINDOW_HIDDEN, 0U);
}

TEST_F(WindowHostTest, F11NeverReachesTheObserver) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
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
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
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

TEST_F(WindowHostTest, LosingFocusReleasesHeldButtonsAndHoldsMotionBackUntilTheNextPress) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    (void)Pump();
    const auto push = [&](std::uint32_t type, std::uint8_t button = 0, float x = 0) {
        SDL_Event event{};
        event.type = type;
        if (type == SDL_EVENT_MOUSE_MOTION) {
            event.motion.windowID = game;
            event.motion.x = x;
        } else if (type == SDL_EVENT_MOUSE_BUTTON_DOWN || type == SDL_EVENT_MOUSE_BUTTON_UP) {
            event.button.windowID = game;
            event.button.button = button;
            event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            event.button.x = x;
        } else {
            event.window.windowID = game;
        }
        ASSERT_TRUE(SDL_PushEvent(&event));
    };
    const auto pointer = [&] {
        std::vector<platform::PlatformEvent> found;
        for (const platform::PlatformEvent& event : Pump()) {
            if (std::holds_alternative<platform::MouseMotionEvent>(event.payload) ||
                std::holds_alternative<platform::MouseButtonEvent>(event.payload)) {
                found.push_back(event);
            }
        }
        return found;
    };

    push(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT);
    push(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_X1);
    ASSERT_EQ(pointer().size(), 2U);
    push(SDL_EVENT_WINDOW_FOCUS_LOST);
    std::vector<platform::PlatformEvent> events = pointer();
    ASSERT_EQ(events.size(), 2U);
    for (const platform::PlatformEvent& event : events) {
        const auto* button = std::get_if<platform::MouseButtonEvent>(&event.payload);
        ASSERT_NE(button, nullptr);
        EXPECT_FALSE(button->pressed);
    }
    EXPECT_EQ(std::get<platform::MouseButtonEvent>(events[0].payload).button, SDL_BUTTON_LEFT);
    EXPECT_EQ(std::get<platform::MouseButtonEvent>(events[1].payload).button, SDL_BUTTON_X1);

    push(SDL_EVENT_MOUSE_MOTION, 0, 50);
    push(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT);
    EXPECT_TRUE(pointer().empty()) << "no hover in the background and no second release";

    push(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, 70);
    events = pointer();
    ASSERT_EQ(events.size(), 2U);
    const auto* motion = std::get_if<platform::MouseMotionEvent>(&events[0].payload);
    ASSERT_NE(motion, nullptr) << "the client learns where the pointer is before the click";
    EXPECT_FLOAT_EQ(motion->x, 70);
    EXPECT_TRUE(std::get<platform::MouseButtonEvent>(events[1].payload).pressed);

    push(SDL_EVENT_WINDOW_FOCUS_GAINED);
    push(SDL_EVENT_MOUSE_MOTION, 0, 90);
    events = pointer();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_FLOAT_EQ(std::get<platform::MouseMotionEvent>(events[0].payload).x, 90);
}

TEST_F(WindowHostTest, LiveTextInputDoesNotStopARightDragPan) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    SDL_Window* window = host::SdlWindowOf(game);
    ASSERT_TRUE(host::HookMouseLock(MouseLockHook{
        [](void*, MouseLock* lock) {
            lock->current_position = true;
            return true;
        },
        this}));
    host::MarkInGame(true);
    ASSERT_TRUE(host::PublishImeCaret(ImeCaret{10, 10, 100, 20, 0}));
    SDL_Event focus{};
    focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    focus.window.windowID = game;
    ASSERT_TRUE(SDL_PushEvent(&focus));
    (void)Pump();
    ASSERT_TRUE(host::ImeLive());
    ASSERT_FALSE(SDL_GetWindowRelativeMouseMode(window));

    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.windowID = game;
    button.button.button = SDL_BUTTON_RIGHT;
    button.button.down = true;
    ASSERT_TRUE(SDL_PushEvent(&button));
    (void)Pump();
    EXPECT_TRUE(SDL_GetWindowRelativeMouseMode(window));

    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.down = false;
    ASSERT_TRUE(SDL_PushEvent(&button));
    (void)Pump();
    EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(window));
    EXPECT_TRUE(host::ImeLive());
    host::HookMouseLock(std::nullopt);
}

TEST_F(WindowHostTest, TheOverlayEditorKeepsInputFromTheGame) {
    ASSERT_TRUE(host::Start(1000, 600, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(1000, 600));
    ASSERT_NE(game, 0U);
    const auto stack = overlay::Stack::Create();
    const auto editor =
        std::make_shared<overlay::Editor>(stack, [](const std::string&, float) { return std::nullopt; }, nullptr);
    editor->SetKey(SDL_SCANCODE_F8);
    overlay::SetEditor(editor);

    const auto key = [&](SDL_Scancode code, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = game;
        event.key.scancode = code;
        event.key.down = down;
        SDL_PushEvent(&event);
    };
    const auto button = [&](bool down, float x, float y) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.windowID = game;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = x;
        event.button.y = y;
        SDL_PushEvent(&event);
    };
    const auto move = [&](float x, float y) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.windowID = game;
        event.motion.state = SDL_BUTTON_LMASK;
        event.motion.x = x;
        event.motion.y = y;
        SDL_PushEvent(&event);
    };
    const auto reached_the_game = [this] {
        int seen = 0;
        for (const platform::PlatformEvent& event : Pump()) {
            seen += std::holds_alternative<platform::KeyEvent>(event.payload) ||
                    std::holds_alternative<platform::MouseButtonEvent>(event.payload) ||
                    std::holds_alternative<platform::MouseMotionEvent>(event.payload);
        }
        return seen;
    };

    button(true, 10, 10);
    EXPECT_EQ(reached_the_game(), 1);
    key(SDL_SCANCODE_F8, true);
    EXPECT_EQ(reached_the_game(), 1) << "the held button is let go";
    ASSERT_TRUE(editor->open());
    // The view is twice the window's size, as with high DPI.
    stack->NoteView(2000, 1200, 2.0F);
    auto bitmap = std::make_shared<graphics::OverlayBitmap>();
    bitmap->id = 1;
    bitmap->width = bitmap->height = 100;
    bitmap->rgba.assign(100 * 100 * 4, 255);
    const overlay::ItemLayer stats{overlay::Item::kStats, {bitmap, 100, 100, 1.0F}};
    stack->Show({&stats, 1});

    key(SDL_SCANCODE_F8, false);
    button(false, 10, 10);
    key(SDL_SCANCODE_W, true);
    key(SDL_SCANCODE_W, false);
    button(true, 60, 60);
    move(310, 210);
    EXPECT_EQ(reached_the_game(), 0);
    EXPECT_EQ(stack->Where(overlay::Item::kStats), (overlay::Rect{600, 400, 100, 100}));
    button(false, 310, 210);
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.windowID = game;
    wheel.wheel.y = 2.0F;
    wheel.wheel.mouse_x = 320;
    wheel.wheel.mouse_y = 220;
    SDL_PushEvent(&wheel);
    button(true, 320, 220);
    EXPECT_EQ(reached_the_game(), 0);
    EXPECT_FLOAT_EQ(stack->StyleOf(overlay::Item::kStats).size, 1.1F);

    // Closed with the button still down.
    key(SDL_SCANCODE_ESCAPE, true);
    key(SDL_SCANCODE_ESCAPE, false);
    button(false, 310, 210);
    EXPECT_EQ(reached_the_game(), 0);
    EXPECT_FALSE(editor->open());
    key(SDL_SCANCODE_W, true);
    EXPECT_EQ(reached_the_game(), 1);

    // A side button as the key, and the other one still the game's.
    const auto side = [&](Uint8 number) {
        for (const bool down : {true, false}) {
            SDL_Event event{};
            event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.windowID = game;
            event.button.button = number;
            event.button.down = down;
            SDL_PushEvent(&event);
        }
    };
    // The first click after edit mode also tells the game where the pointer is.
    side(SDL_BUTTON_X2);
    (void)reached_the_game();
    editor->SetKey(overlay::kMouseKeys + SDL_BUTTON_X1);
    side(SDL_BUTTON_X2);
    EXPECT_EQ(reached_the_game(), 2);
    side(SDL_BUTTON_X1);
    EXPECT_EQ(reached_the_game(), 0);
    EXPECT_TRUE(editor->open());
    side(SDL_BUTTON_X1);
    EXPECT_EQ(reached_the_game(), 0);
    EXPECT_FALSE(editor->open());
    overlay::SetEditor(nullptr);
}

// A page's password field starts no text input, so nothing else tells its keys from the game's.
TEST_F(WindowHostTest, KeysTypedInAPageOverTheGameAreNotShown) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    const auto feed = std::make_shared<overlay::Feed>([] {}, [] {});
    feed->Watch(true, true);
    overlay::SetFeed(feed);
    const auto press = [&](SDL_Scancode code) {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = game;
        event.key.scancode = code;
        event.key.down = true;
        SDL_PushEvent(&event);
        Pump();
    };

    press(SDL_SCANCODE_W);
    EXPECT_NE(feed->Take().held, 0U);
    host::LendPointer(true);
    EXPECT_EQ(feed->Take().held, 0U) << "what was held is let go";
    press(SDL_SCANCODE_A);
    const overlay::Feed::Taken taken = feed->Take();
    EXPECT_EQ(taken.held | taken.tapped, 0U);
    host::LendPointer(false);
    press(SDL_SCANCODE_D);
    EXPECT_NE(feed->Take().held, 0U);
    overlay::SetFeed(nullptr);
}

TEST_F(WindowHostTest, WakeEndsAWaitEarlyAndReachesNoObserver) {
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    ASSERT_NE(host::OpenWindow(Plain(640, 480)), 0U);
    (void)Pump();
    std::thread waker([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        host::WakeLoop();
    });
    const auto start = std::chrono::steady_clock::now();
    host::AwaitEvents(1000);
    const auto waited = std::chrono::steady_clock::now() - start;
    waker.join();
    EXPECT_LT(waited, std::chrono::milliseconds(500));
    EXPECT_TRUE(Pump().empty());
}

TEST_F(WindowHostTest, ARecreatedGameWindowWaitsForItsOwnFrameAndKeepsSaving) {
    const std::filesystem::path state_file = directory_ / "window-state.json";
    ASSERT_TRUE(host::PersistPlacement(state_file));
    ASSERT_TRUE(host::Start(900, 500, "Roblox"));
    const std::uint32_t first = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(first, 0U);
    ASSERT_TRUE(host::CountPresent(first));
    host::CloseWindow(first);
    EXPECT_FALSE(host::AnyFramePresented());

    const std::uint32_t second = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(second, 0U);
    EXPECT_EQ(host::GameWindowId(), second);
    host::RevealWindow(second, true);
    (void)Pump();
    EXPECT_NE(SDL_GetWindowFlags(host::SdlWindowOf(second)) & SDL_WINDOW_HIDDEN, 0U);
    ASSERT_TRUE(host::CountPresent(second));
    (void)Pump();
    EXPECT_EQ(SDL_GetWindowFlags(host::SdlWindowOf(second)) & SDL_WINDOW_HIDDEN, 0U);

    ASSERT_TRUE(SDL_SetWindowSize(host::SdlWindowOf(second), 820, 460));
    host::Stop();
    const auto stored = LoadPlacement(state_file);
    ASSERT_TRUE(stored && *stored);
    EXPECT_EQ((*stored)->size, (PixelSize{820, 460}));
}

TEST_F(WindowHostTest, IgnoringCloseStillLetsOtherWindowsClose) {
    ASSERT_EQ(setenv("NIGHTCAP_IGNORE_WINDOW_CLOSE", "1", 1), 0);
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    unsetenv("NIGHTCAP_IGNORE_WINDOW_CLOSE");
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    const std::uint32_t dialog = host::OpenWindow(Plain(320, 200));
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

TEST_F(WindowHostTest, AHiddenRunNeverShowsAWindow) {
    ASSERT_EQ(setenv("NIGHTCAP_HIDDEN_WINDOW", "1", 1), 0);
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    unsetenv("NIGHTCAP_HIDDEN_WINDOW");
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    const std::uint32_t dialog = host::OpenWindow(Plain(320, 200));
    for (const std::uint32_t window : {game, dialog}) host::RevealWindow(window, true, true);
    ASSERT_TRUE(host::CountPresent(game));
    (void)Pump();
    for (const std::uint32_t window : {game, dialog})
        EXPECT_NE(SDL_GetWindowFlags(host::SdlWindowOf(window)) & SDL_WINDOW_HIDDEN, 0U);
}

TEST_F(WindowHostTest, AutoExitQuitsAfterTheFirstPresentWithoutWritingState) {
    const std::filesystem::path state_file = directory_ / "window-state.json";
    ASSERT_EQ(setenv("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS", "1", 1), 0);
    ASSERT_TRUE(host::PersistPlacement(state_file));
    ASSERT_TRUE(host::Start(640, 480, "Roblox"));
    unsetenv("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS");
    const std::uint32_t game = host::OpenWindow(Plain(640, 480));
    ASSERT_NE(game, 0U);
    ASSERT_TRUE(host::CountPresent(game));
    bool running = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (running && std::chrono::steady_clock::now() < deadline) {
        (void)Pump(&running);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    EXPECT_FALSE(running);
    host::Stop();
    EXPECT_FALSE(std::filesystem::exists(state_file));
}

}
}
