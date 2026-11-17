# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

if(NOT TARGET Nightcap::Update)
  return()
endif()

add_executable(nightcap-updater main.cc)
target_include_directories(nightcap-updater PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(nightcap-updater PRIVATE
  Nightcap::Update
  Nightcap::RuntimeSupport
  nlohmann_json::nlohmann_json
  Nightcap::CompileOptions)
target_compile_definitions(nightcap-updater PRIVATE
  NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST="${PROJECT_SOURCE_DIR}/config/roblox_compatibility.json"
  NIGHTCAP_DEFAULT_SYSTEM_ROOT="${CMAKE_BINARY_DIR}/darwin-root"
  NIGHTCAP_DEFAULT_RUNTIME="$<TARGET_FILE:nightcap>")
