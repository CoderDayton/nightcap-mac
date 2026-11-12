// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "window/text_input_owner.h"

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace nightcap::window {

namespace {

constexpr TextInputArea kSafeDefaultArea{0, 0, 1, 1, 0};

SDL_TextInputType SdlTextInputType(TextInputKind kind) {
  switch (kind) {
    case TextInputKind::kNumber: return SDL_TEXTINPUT_TYPE_NUMBER;
    case TextInputKind::kEmail: return SDL_TEXTINPUT_TYPE_TEXT_EMAIL;
    case TextInputKind::kPassword: return SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN;
    case TextInputKind::kUsername: return SDL_TEXTINPUT_TYPE_TEXT_USERNAME;
    case TextInputKind::kText: break;
  }
  return SDL_TEXTINPUT_TYPE_TEXT;
}

}  // namespace

WindowTextInputOwner::WindowTextInputOwner(TextInputBackend* backend)
    : backend_(backend) {}

WindowTextInputOwner::~WindowTextInputOwner() { Shutdown(); }

void WindowTextInputOwner::SetEnabled(bool enabled) {
  const bool was_enabled =
      enabled_.exchange(enabled, std::memory_order_acq_rel);
  if (enabled != was_enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    has_pending_command_ = false;
    accepted_generation_ = 0;
  }
  if (!enabled && was_enabled) {
    if (active_) {
      StopAndClear();
    } else if (backend_ != nullptr) {
      backend_->FlushTextEvents();
    }
  }
}

bool WindowTextInputOwner::RequestShowTextInput(
    uint64_t generation, const TextInputArea& area,
    const TextInputOptions& options) {
  if (!enabled_.load(std::memory_order_acquire) || generation == 0) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (!enabled_.load(std::memory_order_relaxed)) {
    return false;
  }
  if (generation < accepted_generation_) {
    return false;
  }
  accepted_generation_ = generation;
  pending_command_ = {CommandType::kShow, generation,
                      area.valid() ? area : kSafeDefaultArea, options};
  has_pending_command_ = true;
  return true;
}

bool WindowTextInputOwner::RequestHideTextInput(uint64_t generation) {
  if (!enabled_.load(std::memory_order_acquire) || generation == 0) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (!enabled_.load(std::memory_order_relaxed)) {
    return false;
  }
  if (generation != accepted_generation_) {
    return false;
  }
  pending_command_ = {CommandType::kHide, generation, {}, {}};
  has_pending_command_ = true;
  return true;
}

bool WindowTextInputOwner::Pump() {
  if (!enabled_.load(std::memory_order_acquire) || backend_ == nullptr) {
    return true;
  }

  Command command;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!has_pending_command_) {
      return true;
    }
    command = pending_command_;
    has_pending_command_ = false;
  }

  if (!focused_) {
    return true;
  }

  if (command.type == CommandType::kHide) {
    // A hide can replace both a pending show and the hide of the previous
    // editor. It must also stop that older editor if the new show was never
    // pumped (Roblox briefly focuses an empty TextBox when closing chat).
    if (!active_ || active_generation_ > command.generation) {
      return true;
    }
    return StopAndClear();
  }

  if (active_ && active_generation_ != command.generation &&
      !StopAndClear()) {
    return false;
  }
  if (active_) {
    active_area_ = command.area;
    return backend_->SetArea(command.area);
  }
  backend_->FlushTextEvents();
  if (!backend_->SetArea(command.area)) {
    return false;
  }
  if (!backend_->Start(command.options)) {
    backend_->ClearArea();
    return false;
  }
  active_ = true;
  active_generation_ = command.generation;
  active_area_ = command.area;
  return true;
}

bool WindowTextInputOwner::OnViewportChanged() {
  if (!active_ || backend_ == nullptr) {
    return true;
  }
  return backend_->SetArea(active_area_);
}

void WindowTextInputOwner::OnFocusGained() { focused_ = true; }

void WindowTextInputOwner::OnFocusLost() {
  focused_ = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    has_pending_command_ = false;
  }
  if (active_) {
    StopAndClear();
  } else if (backend_ != nullptr) {
    backend_->FlushTextEvents();
  }
}

void WindowTextInputOwner::Shutdown() {
  enabled_.store(false, std::memory_order_release);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    has_pending_command_ = false;
  }
  if (active_) {
    StopAndClear();
  } else if (backend_ != nullptr) {
    backend_->FlushTextEvents();
  }
}

bool WindowTextInputOwner::StopAndClear() {
  bool success = true;
  if (backend_ != nullptr) {
    success = backend_->Stop();
    success = backend_->ClearArea() && success;
    backend_->FlushTextEvents();
  }
  active_ = false;
  active_generation_ = 0;
  active_area_ = {};
  return success;
}

bool SdlTextInputBackend::SetArea(const TextInputArea& area) {
  auto* window = static_cast<SDL_Window*>(window_);
  if (window == nullptr) {
    return false;
  }
  // The client's points are SDL's logical window units, so the area passes
  // through as it is.
  const SDL_Rect rect = {area.x, area.y, std::max(1, area.width), std::max(1, area.height)};
  const int cursor = std::max(0, std::min(area.cursor, rect.w));
  return SDL_SetTextInputArea(window, &rect, cursor);
}

bool SdlTextInputBackend::ClearArea() {
  return window_ != nullptr &&
         SDL_SetTextInputArea(static_cast<SDL_Window*>(window_), nullptr, 0);
}

bool SdlTextInputBackend::Start(const TextInputOptions& options) {
  if (window_ == nullptr) {
    return false;
  }
  const SDL_PropertiesID properties = SDL_CreateProperties();
  if (properties == 0) {
    return false;
  }
  bool success = SDL_SetNumberProperty(
      properties, SDL_PROP_TEXTINPUT_TYPE_NUMBER,
      static_cast<Sint64>(
          SdlTextInputType(options.kind)));
  success = SDL_SetBooleanProperty(properties,
                                   SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN,
                                   options.multiline) &&
            success;
  if (success) {
    success = SDL_StartTextInputWithProperties(
        static_cast<SDL_Window*>(window_), properties);
  }
  SDL_DestroyProperties(properties);
  return success;
}

bool SdlTextInputBackend::Stop() {
  return window_ != nullptr &&
         SDL_StopTextInput(static_cast<SDL_Window*>(window_));
}

void SdlTextInputBackend::FlushTextEvents() {
  SDL_FlushEvents(SDL_EVENT_TEXT_EDITING, SDL_EVENT_TEXT_INPUT);
  SDL_FlushEvent(SDL_EVENT_TEXT_EDITING_CANDIDATES);
}

}  // namespace nightcap::window
