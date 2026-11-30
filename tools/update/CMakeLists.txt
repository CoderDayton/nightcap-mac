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
set(NIGHTCAP_RELEASE_KEY "${PROJECT_SOURCE_DIR}/packaging/release/nightcap-mac-release.pub" CACHE FILEPATH
  "Ed25519 public key (PEM) that signs each release's SHA256SUMS; without it Nightcap cannot update itself")
set(_release_key "")
if(EXISTS "${NIGHTCAP_RELEASE_KEY}")
  file(READ "${NIGHTCAP_RELEASE_KEY}" _release_key)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${NIGHTCAP_RELEASE_KEY}")
else()
  message(STATUS "Nightcap: no release key at ${NIGHTCAP_RELEASE_KEY}; Nightcap updates are off in this build")
endif()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/release_key.h"
  CONTENT "#pragma once\ninline constexpr char kReleasePublicKey[] = R\"key(@_release_key@)key\";\n" @ONLY)
target_include_directories(nightcap-updater PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

target_compile_definitions(nightcap-updater PRIVATE
  NIGHTCAP_DEFAULT_COMPATIBILITY_MANIFEST="${PROJECT_SOURCE_DIR}/config/roblox_compatibility.json"
  NIGHTCAP_DEFAULT_SYSTEM_ROOT="${CMAKE_BINARY_DIR}/darwin-root"
  NIGHTCAP_DEFAULT_RUNTIME="$<TARGET_FILE:nightcap>")
