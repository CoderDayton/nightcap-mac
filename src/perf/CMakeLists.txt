# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Threads REQUIRED)

add_library(nightcap_perf STATIC
  frame_rate.cc
  vrr.cc
  saved_graphics.cc
  game_mode.cc
  cpu_cores.cc
  launch_performance.cc
  memory_watch.cc
  host_hardware.cc)
add_library(Nightcap::Perf ALIAS nightcap_perf)
target_include_directories(nightcap_perf PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_perf
  PUBLIC Threads::Threads
  PRIVATE ${CMAKE_DL_LIBS} Nightcap::CompileOptions)

add_library(nightcap_trace STATIC
  trace_json.cc
  trace_writer.cc
  frame_cpu_sampler.cc)
add_library(Nightcap::Trace ALIAS nightcap_trace)
target_include_directories(nightcap_trace PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_trace PUBLIC Threads::Threads PRIVATE Nightcap::CompileOptions)
