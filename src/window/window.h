// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_WINDOW_WINDOW_H_
#define NIGHTCAP_WINDOW_WINDOW_H_

#include <cstdint>
#include <filesystem>
#include <string>

#include "nightcap/base/status.h"
#include "window/platform_event_observer.h"
#include "window/pointer_capture_owner.h"
#include "window/present_observer.h"
#include "window/text_input_owner.h"

struct SDL_Window;

namespace nightcap::window {

// Configures persistent geometry and fullscreen state before Init().
Status ConfigureWindowStatePersistence(const std::filesystem::path& path);

bool Init(int width, int height, const char* title);

// Windows are SDL window IDs; 0 is none. The first window that is not a
// scratch window is the game window: it gets the saved geometry, the
// configured size and title, and the pointer and text-input owners.
enum class Surface { kNone, kOpenGl, kVulkan };

struct WindowOptions {
  std::string title;
  int x = 0;
  int y = 0;
  int width = 1;
  int height = 1;
  bool resizable = false;
  bool borderless = false;
  Surface surface = Surface::kOpenGl;
  // Never shown; a drawable for GL contexts that have no view yet.
  bool scratch = false;
};

std::uint32_t CreateWindow(const WindowOptions& options);
void DestroyWindow(std::uint32_t window);
SDL_Window* FindWindow(std::uint32_t window);
std::uint32_t GameWindow();

// The game window stays hidden until its first frame, then shows if the
// client asked for it.
void ShowWindow(std::uint32_t window, bool visible);
bool SetFullscreen(std::uint32_t window, bool fullscreen);

// Returns false after the user requests quit.
bool PumpEvents();
void WaitEvents(int timeout_ms);
void Wake();

// True when CachedPresentModePolicy() is unthrottled.
bool UnthrottledPresentationRequested();

// Registers the sole consumer of converted input and focus events.
bool SetPlatformEventObserver(PlatformEventObserver observer, void* context);
void ClearPlatformEventObserver();

bool SetMouseLockQueryCallback(MouseLockQueryCallback callback, void* context);
void ClearMouseLockQueryCallback();

void PublishRobloxCursor(CursorShape shape, CursorImagePtr image = nullptr);

// Guest callbacks enqueue state; PumpEvents applies it on SDL's main thread.
void SetWindowTextInputOwnerEnabled(bool enabled);
bool RequestShowTextInput(uint64_t generation, const TextInputArea& area,
                          const TextInputOptions& options);
bool RequestHideTextInput(uint64_t generation);

void* CreateGlContext(std::uint32_t window, int major, int minor);
void DestroyGlContext(void* context);
// A null context releases the current one.
bool MakeCurrent(std::uint32_t window, void* context);

// Returns nullptr before Init().
void* GetGLProcAddress(const char* name);

bool SwapBuffers(std::uint32_t window);
// A frame that reached the window some other way: a Vulkan present.
bool NotePresented(std::uint32_t window);
bool SetSwapInterval(int interval);

bool HasPresentedFrame();
std::uint64_t PresentedFrameCount();

// ClearPresentObserver waits for an in-flight host-present callback.
bool SetPresentObserver(PresentObserver observer, void* context);
void ClearPresentObserver();

void Shutdown();

bool IsInitialised();

}  // namespace nightcap::window

#endif  // NIGHTCAP_WINDOW_WINDOW_H_
