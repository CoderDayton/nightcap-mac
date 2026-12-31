# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.24)

project(Nightcap
  VERSION 0.3.4
  DESCRIPTION "Runs Roblox's macOS client on Linux"
  LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(NIGHTCAP_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(NIGHTCAP_EXPORT_STRESS "Build export_stress, which calls every Darwin export with edge-case arguments" OFF)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(NightcapCompileOptions)
include(NightcapBuildInfo)
include(NightcapIdentity)

# Found here so every directory sees the SDL3 targets.
set(NIGHTCAP_SDL AUTO CACHE STRING "SDL3 window system: AUTO uses it when found, ON requires it, OFF skips it")
set_property(CACHE NIGHTCAP_SDL PROPERTY STRINGS AUTO ON OFF)
if(NIGHTCAP_SDL STREQUAL "ON")
  find_package(SDL3 CONFIG REQUIRED)
elseif(NOT NIGHTCAP_SDL STREQUAL "OFF")
  find_package(SDL3 CONFIG QUIET)
endif()

add_subdirectory(src/macho)
add_subdirectory(src/loader)
add_subdirectory(src/instance)
add_subdirectory(src/perf)
add_subdirectory(src/network)
add_subdirectory(src/runtime)
add_subdirectory(src/diagnostics)
add_subdirectory(src/desktop)
add_subdirectory(src/auth)
add_subdirectory(src/config)
add_subdirectory(src/platform)
add_subdirectory(src/audio)
add_subdirectory(src/graphics)
add_subdirectory(src/overlay)
add_subdirectory(src/session)
add_subdirectory(src/air)
add_subdirectory(src/upscale)
add_subdirectory(src/metal)
add_subdirectory(src/vr)
add_subdirectory(src/window)
add_subdirectory(src/update)
add_subdirectory(src/settings)
add_subdirectory(src/ui)
add_subdirectory(src/webview)
add_subdirectory(src/darwin)
add_subdirectory(tools/macho-inspect)
add_subdirectory(tools/loader-probe)
add_subdirectory(tools/darwin-tbd)
add_subdirectory(tools/run)
add_subdirectory(tools/update)

include(NightcapMachOFixtures)
include(NightcapLibcxx)
include(NightcapInstall)
include(NightcapPackage)

include(CTest)
add_subdirectory(tools/perf)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
