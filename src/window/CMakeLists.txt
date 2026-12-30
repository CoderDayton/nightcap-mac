# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# The game window's helpers: input pacing, pointer capture and cursors, text
# input, and the gates between the SDL thread and the client's threads.
if(NOT TARGET Nightcap::Platform)
  return()
endif()

add_library(nightcap_window_support STATIC
  held_motion.cc
  ime.cc
  mouse_grab.cc
  pan_jump_log.cc
  sdl_mouse.cc
  steam_overlay.cc
  stock_cursors.cc
  theme_cursor.cc
  window_flags.cc
  x11_held_crossings.cc
  x11_pointer.cc)
add_library(Nightcap::WindowSupport ALIAS nightcap_window_support)
# Includes are "window/<name>.h", private to the window module and its tests.
target_include_directories(nightcap_window_support PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(nightcap_window_support
  PUBLIC Nightcap::Platform
  PRIVATE ${CMAKE_DL_LIBS} Nightcap::CompileOptions)

# The window host: SDL session, the game window with its saved geometry, GL
# contexts and presents, and the event pump.
find_package(nlohmann_json QUIET)
if(NOT TARGET Nightcap::Graphics OR NOT TARGET nlohmann_json::nlohmann_json)
  message(STATUS "Nightcap: the SDL window needs Vulkan headers and nlohmann_json; not built")
  return()
endif()

add_library(nightcap_window STATIC
  gl_overlay.cc
  state_store.cc
  window.cc)
add_library(Nightcap::Window ALIAS nightcap_window)
target_link_libraries(nightcap_window
  PUBLIC Nightcap::WindowSupport
  PRIVATE Nightcap::Graphics Nightcap::Overlay Nightcap::X11 Nightcap::RuntimeSupport Nightcap::Perf nlohmann_json::nlohmann_json Nightcap::CompileOptions)
