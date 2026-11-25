# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_library(nightcap_vr_state STATIC device_state.cc runtime_choice.cc bindings.cc)
add_library(Nightcap::VrState ALIAS nightcap_vr_state)
target_include_directories(nightcap_vr_state PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_vr_state PRIVATE Nightcap::CompileOptions)

set(NIGHTCAP_VR AUTO CACHE STRING "OpenXR VR: AUTO builds it when the OpenXR headers are found, ON requires them, OFF skips it")
set_property(CACHE NIGHTCAP_VR PROPERTY STRINGS AUTO ON OFF)
if(NIGHTCAP_VR STREQUAL "OFF")
  return()
endif()

find_package(Vulkan QUIET)
find_path(NIGHTCAP_OPENXR_INCLUDE_DIR openxr/openxr.h)
if(NOT NIGHTCAP_OPENXR_INCLUDE_DIR OR NOT TARGET Vulkan::Vulkan)
  if(NIGHTCAP_VR STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_VR=ON needs the OpenXR and Vulkan headers")
  endif()
  message(STATUS "Nightcap: VR needs the OpenXR headers; not built")
  return()
endif()

add_library(nightcap_vr STATIC
  api.cc
  session.cc
  frames.cc)
add_library(Nightcap::Vr ALIAS nightcap_vr)
target_include_directories(nightcap_vr
  PUBLIC "${PROJECT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(nightcap_vr SYSTEM PUBLIC "${NIGHTCAP_OPENXR_INCLUDE_DIR}")
target_compile_definitions(nightcap_vr PUBLIC XR_USE_GRAPHICS_API_VULKAN)
target_link_libraries(nightcap_vr
  PUBLIC Nightcap::VrState Vulkan::Vulkan
  PRIVATE ${CMAKE_DL_LIBS} Nightcap::CompileOptions)
