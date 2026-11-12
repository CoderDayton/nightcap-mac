// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_PLATFORM_PLATFORM_RUNTIME_H_
#define NIGHTCAP_PLATFORM_PLATFORM_RUNTIME_H_

#include <cstdint>
#include <memory>
#include <string>

#include "nightcap/base/status.h"
#include "nightcap/platform/events.h"

namespace nightcap::platform {

enum class WindowSurfaceApi { kOpenGl, kVulkan };

enum class NativeWindowSystem { kUnknown, kX11, kWayland };

struct WindowOptions {
  int width = 1280;
  int height = 720;
  std::string title = "Roblox";
  WindowSurfaceApi surface_api = WindowSurfaceApi::kOpenGl;
  bool high_pixel_density = false;
  bool initially_hidden = true;
  // SDL's dummy driver has no native handle; only tests turn this off.
  bool require_native_window = true;
};

struct NativeWindowDescriptor {
  NativeWindowSystem window_system = NativeWindowSystem::kUnknown;
  WindowSurfaceApi surface_api = WindowSurfaceApi::kOpenGl;
  void* backend_window = nullptr;
  void* native_display = nullptr;
  std::uintptr_t native_window = 0;
  void* native_surface = nullptr;
  void* native_egl_window = nullptr;

  bool HasPlatformHandle() const {
    if (window_system == NativeWindowSystem::kX11) return native_display != nullptr && native_window != 0;
    if (window_system == NativeWindowSystem::kWayland) return native_display != nullptr && native_surface != nullptr;
    return false;
  }
};

// The game window, owned by the main thread. GL contexts and Vulkan devices
// belong to the graphics backend, never to this.
class PlatformRuntime {
 public:
  virtual ~PlatformRuntime() = default;

  virtual Status Initialize(const WindowOptions& options) = 0;
  virtual void Shutdown() = 0;
  virtual bool IsInitialized() const = 0;

  // OK with *has_event false once nothing supported is queued.
  virtual Status PollEvent(PlatformEvent* event, bool* has_event) = 0;
  virtual Status SetTextInputEnabled(bool enabled) = 0;
  virtual Status ShowWindow() = 0;

  virtual NativeWindowDescriptor GetNativeWindow() const = 0;
};

std::unique_ptr<PlatformRuntime> CreateSdlPlatformRuntime();

}

#endif  // NIGHTCAP_PLATFORM_PLATFORM_RUNTIME_H_
