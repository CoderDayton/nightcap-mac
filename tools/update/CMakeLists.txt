# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

add_executable(nightcap-updater main.cc)
target_compile_definitions(nightcap-updater PRIVATE
  NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST="${CMAKE_SOURCE_DIR}/config/roblox_compatibility.json"
  NIGHTCAP_DEFAULT_SYSTEM_ROOT="${CMAKE_BINARY_DIR}/darwin-root"
  NIGHTCAP_DEFAULT_RUNTIME="$<TARGET_FILE:nightcap-run>")
target_link_libraries(nightcap-updater PRIVATE
  Nightcap::Update
  Nightcap::RuntimeSupport
  Nightcap::CompileOptions)
