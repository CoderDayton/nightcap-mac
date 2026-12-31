// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/platform/mac_keys.h"

namespace nightcap::darwin {
namespace {

using appkit::EventKind;
using appkit::RawEvent;

// SDL's events through the window host to what AppKit gets, on SDL's offscreen driver.
class SdlBackendTest : public ::testing::Test {
protected:
    void SetUp() override {
        if (std::getenv("NIGHTCAP_SDL_TEST") != nullptr) GTEST_SKIP() << "the window host belongs to the GPU tests";
        ASSERT_TRUE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "offscreen", SDL_HINT_OVERRIDE));
        backend_ = appkit::make_sdl_backend();
        ASSERT_NE(backend_, nullptr);
        window_ = backend_->create_window({});
        ASSERT_NE(window_, 0);
        Poll();
    }

    void TearDown() override {
        use_host_displays(false);
        SDL_SetModState(SDL_KMOD_NONE);
        backend_.reset();
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    }

    std::vector<RawEvent> Poll() {
        std::vector<RawEvent> events;
        backend_->poll(0, events);
        return events;
    }

    RawEvent Only(EventKind kind) {
        std::vector<RawEvent> found;
        for (RawEvent& event : Poll()) {
            if (event.kind == kind) found.push_back(std::move(event));
        }
        EXPECT_EQ(found.size(), 1U);
        return found.empty() ? RawEvent{} : found.front();
    }

    void PushKey(SDL_Scancode scancode, SDL_Keymod mod) {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = static_cast<SDL_WindowID>(window_);
        event.key.scancode = scancode;
        event.key.key = SDL_GetKeyFromScancode(scancode, mod, true);
        event.key.mod = mod;
        event.key.down = true;
        ASSERT_TRUE(SDL_PushEvent(&event));
    }

    RawEvent Press(SDL_Scancode scancode, SDL_Keymod mod = SDL_KMOD_NONE) {
        PushKey(scancode, mod);
        return Only(EventKind::kKeyDown);
    }

    void PushMotion(SDL_MouseButtonFlags held) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.windowID = static_cast<SDL_WindowID>(window_);
        event.motion.state = held;
        event.motion.x = 5, event.motion.y = 6;
        ASSERT_TRUE(SDL_PushEvent(&event));
    }

    void PushDrop(std::uint32_t type, const char* data) {
        SDL_Event event{};
        event.type = type;
        event.drop.windowID = static_cast<SDL_WindowID>(window_);
        event.drop.x = 7, event.drop.y = 8;
        event.drop.data = data;
        ASSERT_TRUE(SDL_PushEvent(&event));
    }

    std::unique_ptr<appkit::Backend> backend_;
    int window_ = 0;
};

TEST_F(SdlBackendTest, StudioGetsDroppedFilesTogether) {
    use_host_displays(true);
    for (int drop = 0; drop < 2; ++drop) {
        PushDrop(SDL_EVENT_DROP_BEGIN, nullptr);
        PushDrop(SDL_EVENT_DROP_FILE, "/tmp/one.fbx");
        PushDrop(SDL_EVENT_DROP_FILE, "/tmp/two.png");
        PushDrop(SDL_EVENT_DROP_COMPLETE, nullptr);
        const RawEvent dropped = Only(EventKind::kDrop);
        EXPECT_EQ(dropped.files, (std::vector<std::string>{"/tmp/one.fbx", "/tmp/two.png"}));
        EXPECT_EQ(dropped.window, window_);
        EXPECT_EQ(dropped.x, 7);
    }
}

// Studio's first window can be a dialog, which presents no Roblox frame.
TEST_F(SdlBackendTest, StudiosFirstWindowComesBackAfterItWasHidden) {
    use_host_displays(true);
    const auto hidden = [&] {
        return (SDL_GetWindowFlags(SDL_GetWindowFromID(static_cast<SDL_WindowID>(window_))) & SDL_WINDOW_HIDDEN) != 0;
    };
    for (int opened = 0; opened < 2; ++opened) {
        backend_->show(window_, true);
        EXPECT_FALSE(hidden()) << "opened " << opened;
        backend_->show(window_, false);
        EXPECT_TRUE(hidden()) << "closed " << opened;
    }
}

class StudioWindowsTest : public SdlBackendTest {
protected:
    void SetUp() override {
        use_host_displays(true);
        SdlBackendTest::SetUp();
    }

    int Open(const char* title, int width, int height) {
        appkit::WindowSpec spec;
        spec.title = title;
        spec.width = width, spec.height = height;
        return backend_->create_window(spec);
    }

    void ExpectLook(int window, const char* title, int width, int height) {
        SDL_Window* const shown = SDL_GetWindowFromID(static_cast<SDL_WindowID>(window));
        EXPECT_STREQ(SDL_GetWindowTitle(shown), title);
        int w = 0, h = 0;
        SDL_GetWindowSize(shown, &w, &h);
        EXPECT_EQ(w, width) << title;
        EXPECT_EQ(h, height) << title;
    }
};

// The splash goes first, and the next window opened must not take its place as the game's.
TEST_F(StudioWindowsTest, EveryWindowKeepsItsOwnTitleAndSize) {
    backend_->destroy_window(window_);
    const int splash = Open("Splash", 400, 130);
    ExpectLook(splash, "Splash", 400, 130);
    backend_->destroy_window(splash);
    const int dialog = Open("Settings", 200, 120);
    ExpectLook(dialog, "Settings", 200, 120);
    backend_->set_title(dialog, "Studio Settings");
    ExpectLook(dialog, "Studio Settings", 200, 120);
}

TEST_F(StudioWindowsTest, AWindowKeepsWithinItsSizeLimits) {
    const int dialog = Open("Dialog", 200, 120);
    backend_->set_size_limits(dialog, {200, 120, 200, 120});
    backend_->set_frame(dialog, 0, 0, 300, 90);
    ExpectLook(dialog, "Dialog", 200, 120);
    // Limits wholly above the old ones, then wholly below.
    backend_->set_size_limits(dialog, {400, 300, 400, 300});
    ExpectLook(dialog, "Dialog", 400, 300);
    backend_->set_size_limits(dialog, {100, 80, 150, 90});
    ExpectLook(dialog, "Dialog", 150, 90);
    backend_->set_size_limits(dialog, {});
    backend_->set_frame(dialog, 0, 0, 640, 480);
    ExpectLook(dialog, "Dialog", 640, 480);
}

TEST_F(StudioWindowsTest, F11IsStudiosFullScreenShortcut) {
    const RawEvent key = Press(SDL_SCANCODE_F11);
    EXPECT_EQ(key.window, window_);
    EXPECT_EQ(key.modifiers, platform::kMacFlagCommand | platform::kMacFlagControl);
    EXPECT_EQ(key.unmodified_text, "f");
    EXPECT_EQ(key.key, 3U);
    EXPECT_EQ(Press(SDL_SCANCODE_F11, SDL_KMOD_LSHIFT).modifiers, platform::kMacFlagShift);
    EXPECT_EQ(SDL_GetWindowFlags(SDL_GetWindowFromID(static_cast<SDL_WindowID>(window_))) & SDL_WINDOW_FULLSCREEN, 0U);
}

TEST_F(StudioWindowsTest, CtrlShiftVPastesTextWhileTypingAndStaysPasteIntoForObjects) {
    constexpr SDL_Keymod kHeld = SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT;
    constexpr std::uint32_t kPaste = platform::kMacFlagCommand;
    constexpr std::uint32_t kPasteInto = platform::kMacFlagCommand | platform::kMacFlagShift;
    backend_->set_clipboard("print(1)");
    EXPECT_EQ(Press(SDL_SCANCODE_V, kHeld).modifiers, kPasteInto) << "nothing to type in";

    backend_->start_text_input(window_, {10, 10, 1, 16});
    EXPECT_EQ(Press(SDL_SCANCODE_V, kHeld).modifiers, kPaste);
    EXPECT_EQ(Press(SDL_SCANCODE_Z, kHeld).modifiers, kPasteInto) << "another shortcut keeps its Shift";

    backend_->set_clipboard_formats("{}", {{"application/x-roblox-studio", "objects"}});
    EXPECT_EQ(Press(SDL_SCANCODE_V, kHeld).modifiers, kPasteInto);
}

TEST_F(SdlBackendTest, ThePlayerIgnoresDroppedFiles) {
    PushDrop(SDL_EVENT_DROP_FILE, "/tmp/one.fbx");
    PushDrop(SDL_EVENT_DROP_COMPLETE, nullptr);
    for (const RawEvent& event : Poll()) EXPECT_NE(event.kind, EventKind::kDrop);
}

TEST_F(SdlBackendTest, StudioGetsTheCharactersOfKeysThatTypeNone) {
    use_host_displays(true);
    EXPECT_EQ(Press(SDL_SCANCODE_RETURN).text, "\r");
    EXPECT_EQ(Press(SDL_SCANCODE_BACKSPACE).text, "\x7f");
    EXPECT_EQ(Press(SDL_SCANCODE_TAB).text, "\t");
    EXPECT_EQ(Press(SDL_SCANCODE_TAB, SDL_KMOD_LSHIFT).text, "\x19");
    EXPECT_EQ(Press(SDL_SCANCODE_ESCAPE).text, "\x1b");
    EXPECT_EQ(Press(SDL_SCANCODE_LEFT).text, "\xef\x9c\x82");
    EXPECT_EQ(Press(SDL_SCANCODE_F5).text, "\xef\x9c\x88");
    EXPECT_EQ(Press(SDL_SCANCODE_DELETE).unmodified_text, "\xef\x9c\xa8");
    EXPECT_EQ(Press(SDL_SCANCODE_A).text, "a");
}

TEST_F(SdlBackendTest, OnlyStudioGetsTheKeysAMacLacks) {
    for (const SDL_Scancode key : {SDL_SCANCODE_INSERT, SDL_SCANCODE_APPLICATION, SDL_SCANCODE_NONUSBACKSLASH})
        EXPECT_EQ(Press(key).key, platform::kNoMacKey) << key;
    use_host_displays(true);
    const RawEvent insert = Press(SDL_SCANCODE_INSERT);
    EXPECT_EQ(insert.key, 114U);
    EXPECT_EQ(insert.text, "\xef\x9c\xa7");
    const RawEvent menu = Press(SDL_SCANCODE_APPLICATION);
    EXPECT_EQ(menu.key, platform::kMacMenuKey);
    EXPECT_EQ(menu.text, "\xef\x9c\xb5");
    EXPECT_EQ(Press(SDL_SCANCODE_NONUSBACKSLASH).key, 10U);
}

TEST_F(SdlBackendTest, StudioGetsCtrlAsCommand) {
    use_host_displays(true);
    const RawEvent copy = Press(SDL_SCANCODE_C, SDL_KMOD_LCTRL);
    EXPECT_EQ(copy.modifiers, platform::kMacFlagCommand);
    EXPECT_EQ(copy.text, "c");
    EXPECT_EQ(Press(SDL_SCANCODE_Z, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT).modifiers,
              platform::kMacFlagCommand | platform::kMacFlagShift);
    EXPECT_EQ(Press(SDL_SCANCODE_C, SDL_KMOD_LGUI).modifiers, platform::kMacFlagControl);

    PushKey(SDL_SCANCODE_LCTRL, SDL_KMOD_LCTRL);
    const RawEvent ctrl = Only(EventKind::kFlagsChanged);
    EXPECT_EQ(ctrl.key, 55U);
    EXPECT_EQ(platform::WithoutKeySides(ctrl.modifiers), platform::kMacFlagCommand);
}

TEST_F(SdlBackendTest, OnlyStudioTellsRightCtrlFromLeftAndItsShortcutsStay) {
    PushKey(SDL_SCANCODE_RCTRL, SDL_KMOD_RCTRL);
    EXPECT_EQ(Only(EventKind::kFlagsChanged).modifiers, platform::kMacFlagControl);
    use_host_displays(true);
    PushKey(SDL_SCANCODE_RCTRL, SDL_KMOD_RCTRL);
    EXPECT_EQ(Only(EventKind::kFlagsChanged).modifiers, 0x42100U);
    EXPECT_EQ(Press(SDL_SCANCODE_C, SDL_KMOD_RCTRL).modifiers, platform::kMacFlagCommand);
}

TEST_F(SdlBackendTest, OnlyStudioHearsOfANewKeyboardLayout) {
    SDL_Event event{};
    event.type = SDL_EVENT_KEYMAP_CHANGED;
    ASSERT_TRUE(SDL_PushEvent(&event));
    EXPECT_TRUE(Poll().empty());
    use_host_displays(true);
    ASSERT_TRUE(SDL_PushEvent(&event));
    Only(EventKind::kKeyboardLayout);
}

TEST_F(SdlBackendTest, TheKeypadFollowsNumLockInStudio) {
    use_host_displays(true);
    const RawEvent digit = Press(SDL_SCANCODE_KP_7, SDL_KMOD_NUM);
    EXPECT_EQ(digit.text, "7");
    EXPECT_EQ(digit.key, 89U);
    const RawEvent home = Press(SDL_SCANCODE_KP_7);
    EXPECT_EQ(home.text, "\xef\x9c\xa9");
    EXPECT_EQ(home.key, 115U);
}

TEST_F(SdlBackendTest, ThePlayersKeysStayAsTheyAre) {
    EXPECT_EQ(Press(SDL_SCANCODE_RETURN).text, "");
    EXPECT_EQ(Press(SDL_SCANCODE_F5).text, "");
    const RawEvent key = Press(SDL_SCANCODE_C, SDL_KMOD_LCTRL);
    EXPECT_EQ(key.modifiers, platform::kMacFlagControl);
    PushKey(SDL_SCANCODE_LCTRL, SDL_KMOD_LCTRL);
    EXPECT_EQ(Only(EventKind::kFlagsChanged).key, 59U);
}

TEST_F(SdlBackendTest, StudioDragsWithEveryButton) {
    use_host_displays(true);
    const auto drag = [&](SDL_MouseButtonFlags held) {
        PushMotion(held);
        return Only(EventKind::kMouseDragged).button;
    };
    EXPECT_EQ(drag(SDL_BUTTON_LMASK), 0);
    EXPECT_EQ(drag(SDL_BUTTON_RMASK), 1);
    EXPECT_EQ(drag(SDL_BUTTON_MMASK), 2);
    EXPECT_EQ(drag(SDL_BUTTON_X1MASK), 3);
    EXPECT_EQ(drag(SDL_BUTTON_MMASK | SDL_BUTTON_RMASK), 1);
    PushMotion(0);
    Only(EventKind::kMouseMoved);
}

TEST_F(SdlBackendTest, ThePlayerDragsWithTheLeftButtonOnly) {
    PushMotion(SDL_BUTTON_RMASK);
    Only(EventKind::kMouseMoved);
    PushMotion(SDL_BUTTON_LMASK);
    EXPECT_EQ(Only(EventKind::kMouseDragged).button, 0);
}

// A stand-in zenity: writes its arguments to `asked` and picks what `picks` holds, or cancels when that is empty.
TEST_F(SdlBackendTest, AFilePanelOpensTheDesktopsFileWindow) {
    namespace fs = std::filesystem;
    const fs::path folder = fs::path(::testing::TempDir()) / ("nightcap-zenity-" + std::to_string(::getpid()));
    fs::create_directories(folder);
    const fs::path tool = folder / "zenity", asked = folder / "asked", picks = folder / "picks";
    std::ofstream(tool) << "#!/bin/sh\n[ \"$1\" = --version ] && { echo 4.0.1; exit 0; }\nprintf '%s\\n' \"$@\" > '"
                        << asked.string() << "'\n[ -s '" << picks.string() << "' ] || exit 1\ncat '" << picks.string()
                        << "'\n";
    fs::permissions(tool, fs::perms::owner_all);
    const std::string path = std::getenv("PATH");
    ::setenv("PATH", (folder.string() + ":" + path).c_str(), 1);
    ASSERT_TRUE(SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "zenity"));

    const auto pick = [&](const appkit::FilePanel& panel, const std::string& answer) {
        std::ofstream(picks) << answer;
        std::atomic<bool> done{false};
        std::vector<std::string> paths{"unanswered"};
        backend_->pick_files(panel, [&](std::vector<std::string> picked) {
            paths = std::move(picked);
            done = true;
        });
        for (int i = 0; i < 500 && !done; ++i) SDL_Delay(10);
        EXPECT_TRUE(done);
        return paths;
    };
    const auto arguments = [&] {
        std::ifstream file(asked);
        return std::string(std::istreambuf_iterator<char>(file), {});
    };

    appkit::FilePanel panel;
    panel.window = window_;
    panel.many = true;
    panel.title = "Import";
    panel.folder = "/tmp";
    panel.extensions = {"fbx", "obj"};
    EXPECT_EQ(pick(panel, "/tmp/a b.fbx\n/tmp/c.obj\n"), (std::vector<std::string>{"/tmp/a b.fbx", "/tmp/c.obj"}));
    EXPECT_NE(arguments().find("--multiple\n--filename\n/tmp/\n"), std::string::npos) << arguments();
    EXPECT_NE(arguments().find("--title\nImport\n"), std::string::npos) << arguments();
    EXPECT_NE(arguments().find("--file-filter=*.fbx, *.obj | "), std::string::npos) << arguments();
    EXPECT_NE(arguments().find("--file-filter=All files | *"), std::string::npos) << arguments();

    panel = {};
    panel.kind = appkit::FilePanel::Kind::kSave;
    panel.folder = "/tmp", panel.name = "Place.rbxl";
    EXPECT_TRUE(pick(panel, "").empty());
    EXPECT_NE(arguments().find("--save\n--confirm-overwrite\n--filename\n/tmp/Place.rbxl\n"), std::string::npos)
        << arguments();

    panel.extensions = {"rbxl"};
    panel.types = {{"Places (*.rbxl)", {"rbxl"}}, {"Models (*.rbxm *.rbxmx)", {"rbxm", "rbxmx"}}, {"All (*)", {}}};
    EXPECT_TRUE(pick(panel, "").empty());
    // SDL spells each pattern in both cases.
    EXPECT_NE(arguments().find("--file-filter=Places (*.rbxl) | *.[rR][bB][xX][lL]\n"
                               "--file-filter=Models (*.rbxm *.rbxmx) | *.[rR][bB][xX][mM] *.[rR][bB][xX][mM][xX]\n"
                               "--file-filter=All (*) | *"),
              std::string::npos)
        << arguments();

    // One that doesn't start: Nightcap's own window is asked instead.
    std::ofstream(tool) << "#!/bin/sh\n[ \"$1\" = --version ] && { echo 4.0.1; exit 0; }\nexit 5\n";
    set_file_window_handler(+[](const appkit::FilePanel& asked_panel) {
        return std::vector<std::string>{"/own/" + asked_panel.name + "." + asked_panel.types.at(0).extensions.at(0)};
    });
    EXPECT_EQ(pick(panel, ""), std::vector<std::string>{"/own/Place.rbxl.rbxl"});
    set_file_window_handler(nullptr);
    EXPECT_TRUE(pick(panel, "").empty());

    SDL_ResetHint(SDL_HINT_FILE_DIALOG_DRIVER);
    ::setenv("PATH", path.c_str(), 1);
    fs::remove_all(folder);
}

}  // namespace
}  // namespace nightcap::darwin
