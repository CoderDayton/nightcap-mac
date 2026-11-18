# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(nlohmann_json REQUIRED)
find_package(Threads REQUIRED)

add_library(nightcap_perf STATIC
  frame_rate.cc
  game_mode.cc
  memory_watch.cc
  host_hardware.cc)
add_library(Nightcap::Perf ALIAS nightcap_perf)
target_include_directories(nightcap_perf PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_perf
  PUBLIC Threads::Threads
  PRIVATE nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS} Nightcap::CompileOptions)
