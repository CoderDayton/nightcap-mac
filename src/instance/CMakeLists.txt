# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(nlohmann_json REQUIRED)
find_package(Threads REQUIRED)

add_library(nightcap_instance STATIC
  app_cache.cc
  install.cc
  instance_dir.cc
  instance_lock.cc
  launch_link.cc
  spawn.cc
  channel.cc
  running_game.cc)
add_library(Nightcap::Instance ALIAS nightcap_instance)
target_include_directories(nightcap_instance PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_instance
  PUBLIC Threads::Threads
  PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)
