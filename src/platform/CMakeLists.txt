# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# The SDL3 side of Nightcap: window, events, clipboard, displays, gamepads and
# camera. Built only when the root finds SDL3 (NIGHTCAP_SDL).
if(NOT TARGET SDL3::SDL3)
  return()
endif()

# The 48 px icon, embedded for X11's _NET_WM_ICON.
set(icon_png "${PROJECT_SOURCE_DIR}/packaging/icons/hicolor/48x48/apps/io.github.CoderDayton.nightcap-mac.png")
set(icon_header "${PROJECT_BINARY_DIR}/generated/platform/window_icon_png.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${icon_png}")
file(READ "${icon_png}" icon_hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," icon_bytes "${icon_hex}")
set(studio_png "${PROJECT_SOURCE_DIR}/packaging/icons/hicolor/48x48/apps/io.github.CoderDayton.nightcap-mac-studio.png")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${studio_png}")
file(READ "${studio_png}" studio_hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," studio_bytes "${studio_hex}")
file(CONFIGURE OUTPUT "${icon_header}" CONTENT
  "inline constexpr unsigned char kWindowIconPng[] = {${icon_bytes}};\ninline constexpr unsigned char kStudioIconPng[] = {${studio_bytes}};\n")

add_library(nightcap_platform STATIC
  mac_keys.cc
  sdl_application.cc
  sdl/clipboard.cc
  sdl_camera.cc
  sdl_display_refresh.cc
  sdl/events.cc
  sdl/relative_mode.cc
  sdl_gamepad.cc)
add_library(Nightcap::Platform ALIAS nightcap_platform)
target_include_directories(nightcap_platform
  PUBLIC "${PROJECT_SOURCE_DIR}/include"
  PRIVATE "${PROJECT_BINARY_DIR}/generated/platform")
target_compile_definitions(nightcap_platform PRIVATE "NIGHTCAP_PROJECT_VERSION=\"${PROJECT_VERSION}\"")
target_link_libraries(nightcap_platform
  PUBLIC SDL3::SDL3
  PRIVATE Nightcap::CompileOptions)
