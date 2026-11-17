// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_WINDOW_WINDOW_H_
#define NIGHTCAP_WINDOW_WINDOW_H_

#include <cstdint>
#include <filesystem>
#include <string>

#include "nightcap/base/result.h"
#include "nightcap/platform/events.h"
#include "window/pointer_capture_owner.h"
#include "window/text_input_owner.h"

struct SDL_Window;

namespace nightcap::window {

using PlatformEventObserver = void (*)(void* context, const platform::PlatformEvent& event);

Result<void> ConfigureWindowStatePersistence(const std::filesystem::path& path);
bool Init(int width, int height, const char* title);

enum class Surface { kNone, kOpenGl, kVulkan };

struct WindowOptions {
  std::string title;
  int x = 0, y = 0, width = 1, height = 1;
  bool resizable = false, borderless = false;
  Surface surface = Surface::kOpenGl;
  bool scratch = false;
};

std::uint32_t CreateWindow(const WindowOptions& options);
void DestroyWindow(std::uint32_t window);
SDL_Window* FindWindow(std::uint32_t window);
std::uint32_t GameWindow();
void ShowWindow(std::uint32_t window, bool visible);
bool SetFullscreen(std::uint32_t window, bool fullscreen);
bool PumpEvents();
void WaitEvents(int timeout_ms);
void Wake();
bool UnthrottledPresentationRequested();
bool SetPlatformEventObserver(PlatformEventObserver observer, void* context);
void ClearPlatformEventObserver();
bool SetMouseLockQueryCallback(MouseLockQueryCallback callback, void* context);
void ClearMouseLockQueryCallback();
void SetGameSessionActive(bool active);
void PublishRobloxCursor(CursorShape shape, CursorImagePtr image = nullptr);
bool RequestShowTextInput(std::uint64_t generation, const TextInputArea& area, const TextInputOptions& options);
bool RequestHideTextInput(std::uint64_t generation);
void* CreateGlContext(std::uint32_t window, int major, int minor);
void DestroyGlContext(void* context);
bool MakeCurrent(std::uint32_t window, void* context);
void* GetGLProcAddress(const char* name);
bool SwapBuffers(std::uint32_t window);
bool NotePresented(std::uint32_t window);
bool SetSwapInterval(int interval);
bool HasPresentedFrame();
void Shutdown();
bool IsInitialised();

}

#endif
