# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

# Present-mode policy from Nightcap 0.x. It names Vulkan present modes, so it
# needs the Vulkan headers.
find_package(Vulkan QUIET)
if(NOT TARGET Vulkan::Headers)
  message(STATUS "Nightcap: no Vulkan headers; the SDL window is not built")
  return()
endif()

add_library(nightcap_graphics STATIC present_mode_policy.cc)
add_library(Nightcap::Graphics ALIAS nightcap_graphics)
target_include_directories(nightcap_graphics PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_graphics
  PUBLIC Vulkan::Headers
  PRIVATE Nightcap::CompileOptions)
