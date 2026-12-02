// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string_view>
#include <thread>

#include "nightcap/graphics/surface_commits.h"
#include "window/window.h"

namespace nightcap::window {
namespace {

void* WaylandSymbol(const char* name) {
  static void* const library = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_NOLOAD);
  return library != nullptr ? dlsym(library, name) : nullptr;
}

// OpenGL swaps on NVIDIA send the same explicit-sync requests as Vulkan presents. Without the commit lock in PresentGl,
// a commit between them ends the connection within 3 s on KWin with NVIDIA (Wayland error 71).
TEST(GlPresentRace, CommitsDuringSwapsKeepTheConnection) {
  if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to open a window";
  ASSERT_TRUE(host::Start(640, 360, "Nightcap GL race"));
  // A failed assertion below must not leave the host running for later tests.
  struct Stopper {
    ~Stopper() { host::Stop(); }
  } stopper;
  if (std::string_view(SDL_GetCurrentVideoDriver()) != "wayland") {
    host::Stop();
    GTEST_SKIP() << "Wayland only";
  }
  WindowOptions options;
  options.title = "client";
  options.width = 640;
  options.height = 360;
  options.surface = Surface::kOpenGl;
  const std::uint32_t id = host::OpenWindow(options);
  ASSERT_NE(id, 0U);
  void* context = host::MakeGlContext(id, 3, 2);
  ASSERT_NE(context, nullptr);
  ASSERT_TRUE(host::BindGlContext(id, nullptr));
  // Hidden, the game window draws nothing to race with.
  host::RevealWindow(id, true);

  SDL_Window* window = host::SdlWindowOf(id);
  const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
  void* surface = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
  void* display = SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
  using Marshal = void* (*)(void*, std::uint32_t, const void*, std::uint32_t, std::uint32_t, ...);
  using Version = std::uint32_t (*)(void*);
  using GetError = int (*)(void*);
  const auto marshal = reinterpret_cast<Marshal>(WaylandSymbol("wl_proxy_marshal_flags"));
  const auto version = reinterpret_cast<Version>(WaylandSymbol("wl_proxy_get_version"));
  const auto get_error = reinterpret_cast<GetError>(WaylandSymbol("wl_display_get_error"));
  ASSERT_TRUE(surface != nullptr && display != nullptr && marshal != nullptr && version != nullptr &&
              get_error != nullptr);

  std::atomic<bool> stop{false};
  std::atomic<int> swaps{0};
  std::thread presenter([&] {
    if (!host::BindGlContext(id, context)) return;
    host::ChooseSwapInterval(0);
    while (!stop.load()) {
      if (host::PresentGl(id)) swaps.fetch_add(1);
    }
    host::BindGlContext(id, nullptr);
  });
  constexpr std::uint32_t kCommit = 6;
  int error = 0;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  for (int i = 0; std::chrono::steady_clock::now() < until && error == 0; ++i) {
    {
      const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
      marshal(surface, kCommit, nullptr, version(surface), 0);
    }
    std::this_thread::sleep_for(std::chrono::microseconds(100));
    if (i % 100 == 0) {
      host::DispatchEvents();
      error = get_error(display);
    }
  }
  stop.store(true);
  presenter.join();
  error = error != 0 ? error : get_error(display);
  host::DropGlContext(context);
  host::CloseWindow(id);
  host::Stop();
  EXPECT_EQ(error, 0) << "the compositor ended the connection";
  EXPECT_GT(swaps.load(), 100);
}

// A presenter swapping back to back must not keep the commit lock from a waiting commit. A commit that times out goes
// ahead unlocked, which is the race above.
TEST(GlPresentRace, SwapsDoNotStarveCommits) {
  if (std::getenv("NIGHTCAP_SDL_TEST") == nullptr) GTEST_SKIP() << "set NIGHTCAP_SDL_TEST=1 to open a window";
  ASSERT_TRUE(host::Start(640, 360, "Nightcap GL commits"));
  struct Stopper {
    ~Stopper() { host::Stop(); }
  } stopper;
  if (std::string_view(SDL_GetCurrentVideoDriver()) != "wayland") GTEST_SKIP() << "Wayland only";
  WindowOptions options;
  options.title = "client";
  options.width = 640;
  options.height = 360;
  options.surface = Surface::kOpenGl;
  const std::uint32_t id = host::OpenWindow(options);
  ASSERT_NE(id, 0U);
  void* context = host::MakeGlContext(id, 3, 2);
  ASSERT_NE(context, nullptr);
  ASSERT_TRUE(host::BindGlContext(id, nullptr));
  host::RevealWindow(id, true);

  std::atomic<bool> stop{false};
  std::atomic<int> swaps{0};
  std::thread presenter([&] {
    if (!host::BindGlContext(id, context)) return;
    host::ChooseSwapInterval(0);
    while (!stop.load()) {
      if (host::PresentGl(id)) swaps.fetch_add(1);
    }
    host::BindGlContext(id, nullptr);
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  std::chrono::duration<double> longest{0};
  int unlocked = 0;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  for (int i = 0; std::chrono::steady_clock::now() < until; ++i) {
    const auto asked = std::chrono::steady_clock::now();
    {
      const graphics::SurfaceCommits::Hold commits = graphics::WindowSurfaceCommits().ForCommit();
      if (!commits.held()) ++unlocked;
    }
    longest = std::max<std::chrono::duration<double>>(longest, std::chrono::steady_clock::now() - asked);
    std::this_thread::sleep_for(std::chrono::microseconds(500));
    if (i % 100 == 0) host::DispatchEvents();
  }
  stop.store(true);
  presenter.join();
  host::DropGlContext(context);
  host::CloseWindow(id);
  EXPECT_EQ(unlocked, 0) << "commits timed out; the longest waited " << longest.count() * 1000 << " ms";
  EXPECT_GT(swaps.load(), 100);
}

}  // namespace
}  // namespace nightcap::window
