// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_WINDOW_LOOKS_H_
#define NIGHTCAP_GRAPHICS_WINDOW_LOOKS_H_

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

struct SDL_Window;

namespace nightcap::graphics {

// What KWin draws, asked for over its own Wayland protocols, and on X11 the title bar's colour as a window property;
// elsewhere these do nothing. Main thread only.

std::string TitleBarScheme(std::uint32_t rgb);
// KWin reads the scheme from a file kept in `folder`, one for each colour. No colour is the desktop's own.
void SetTitleBarColor(SDL_Window* window, std::optional<std::uint32_t> rgb, const std::filesystem::path& folder);
void SetWindowShadow(SDL_Window* window, bool on);
// Before the window is destroyed.
void ForgetWindowLooks(SDL_Window* window);
// Before SDL closes its connection.
void CloseWindowLooks();

}  // namespace nightcap::graphics

#endif
