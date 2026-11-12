# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

# The game window's helpers: input pacing, pointer capture and cursors, text
# input, and the gates between the SDL thread and the client's threads.
if(NOT TARGET Nightcap::Platform)
  return()
endif()

add_library(nightcap_window_support STATIC
  creation_policy.cc
  pointer_capture_owner.cc
  right_drag_motion_trace.cc
  text_input_owner.cc)
add_library(Nightcap::WindowSupport ALIAS nightcap_window_support)
# Includes are "window/<name>.h", private to the window module and its tests.
target_include_directories(nightcap_window_support PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(nightcap_window_support
  PUBLIC Nightcap::Platform
  PRIVATE Nightcap::CompileOptions)
