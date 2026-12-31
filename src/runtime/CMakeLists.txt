# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_library(nightcap_runtime_support STATIC
  build_info.cc
  cli/environment.cc
  cli/parse.cc
  cli/usage.cc
  env.cc
  file_transaction.cc
  helper_program.cc
  launch_options.cc
  macho_program.cc
  process/allocator_env.cc
  process/launch_policy.cc
  process/limits.cc
  process/quit.cc
  process/scheduling.cc
  paths.cc
  roblox_cache.cc
  roblox_theme.cc
  text_file.cc)
add_library(Nightcap::RuntimeSupport ALIAS nightcap_runtime_support)
target_include_directories(nightcap_runtime_support PUBLIC "${PROJECT_SOURCE_DIR}/include")
find_package(nlohmann_json REQUIRED)
target_link_libraries(nightcap_runtime_support PUBLIC Nightcap::Instance)
target_link_libraries(nightcap_runtime_support PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)
include(GNUInstallDirs)
set_property(SOURCE helper_program.cc APPEND PROPERTY COMPILE_DEFINITIONS
  NIGHTCAP_INSTALL_LIBDIR="${CMAKE_INSTALL_LIBDIR}")

set_property(SOURCE build_info.cc APPEND PROPERTY COMPILE_DEFINITIONS ${NIGHTCAP_BUILD_INFO_DEFINITIONS})
target_include_directories(nightcap_runtime_support PRIVATE "${NIGHTCAP_BUILD_INFO_DIR}")
add_dependencies(nightcap_runtime_support nightcap_build_info)
