// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_WINDOW_WINDOW_H_
#define NIGHTCAP_WINDOW_WINDOW_H_

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "nightcap/base/result.h"
#include "nightcap/platform/event.h"
#include "window/ime.h"
#include "window/mouse_grab.h"
#include "window/window_flags.h"

struct SDL_Window;

namespace nightcap::window {

template <typename Fn>
struct Hook {
    Fn fn = nullptr;
    void* context = nullptr;
};

using EventObserver = void (*)(void* context, const platform::PlatformEvent& event);
using EventHook = Hook<EventObserver>;
using MouseLockHook = Hook<MouseLockQueryCallback>;

struct WindowOptions {
    std::string title;
    int x = 0, y = 0, width = 1, height = 1;
    bool resizable = false, borderless = false;
    Surface surface = Surface::kOpenGl;
    bool scratch = false;
    // The first window open is the game's, with its title, saved place and pointer grab, unless this is false.
    bool may_be_game = true;
    // For a popup, the window it is attached to; x and y count from that window's top-left.
    std::uint32_t parent = 0;
    Popup popup = Popup::kNone;
};

namespace host {

Result<void> PersistPlacement(const std::filesystem::path& path);
bool Start(int width, int height, const char* title);
void Stop();
bool Running();

std::uint32_t OpenWindow(const WindowOptions& options);
void CloseWindow(std::uint32_t window);
SDL_Window* SdlWindowOf(std::uint32_t window);
std::uint32_t GameWindowId();
// The game window waits for its first Roblox frame unless shown `without_frame`.
void RevealWindow(std::uint32_t window, bool visible, bool without_frame = false);
bool MakeFullscreen(std::uint32_t window, bool fullscreen);

bool DispatchEvents();
void AwaitEvents(int timeout_ms);
void WakeLoop();
// Retitles the game window from any thread, and the game windows opened after it.
void SetGameTitle(std::string title);
bool WantsUnthrottledPresents();

bool HookEvents(std::optional<EventHook> hook);
bool HookMouseLock(std::optional<MouseLockHook> hook);
void HookBeforeVisibilityChange(void (*before)());
void MarkInGame(bool in_game);
// From any thread: releases the game's pointer grab as a focus loss would, and keeps it released until called with
// false. Held keys and buttons are let go.
void LendPointer(bool lent);
void ShowRobloxCursor(CursorShape shape, CursorImagePtr image = nullptr, bool hidden = false);
bool PublishImeCaret(std::optional<ImeCaret> caret);
bool ImeLive();

void* MakeGlContext(std::uint32_t window, int major, int minor);
void DropGlContext(void* context);
bool BindGlContext(std::uint32_t window, void* context);
void* LookupGlProc(const char* name);
bool PresentGl(std::uint32_t window);
bool CountPresent(std::uint32_t window);
bool ChooseSwapInterval(int interval);
bool AnyFramePresented();

}

}

#endif
