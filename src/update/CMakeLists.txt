# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

# The updater from Nightcap 0.x: it downloads Roblox's Mac client and keeps
# the unpacked payloads.
find_package(Threads REQUIRED)
find_package(CURL QUIET)
find_package(OpenSSL QUIET)
find_package(nlohmann_json QUIET)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(MINIZIP QUIET IMPORTED_TARGET minizip)
  pkg_check_modules(LIBELF QUIET IMPORTED_TARGET libelf)
  pkg_check_modules(UPDATE_YAML QUIET IMPORTED_TARGET yaml-0.1)
endif()
if(NOT TARGET CURL::libcurl OR NOT TARGET OpenSSL::Crypto OR
   NOT TARGET nlohmann_json::nlohmann_json OR NOT TARGET PkgConfig::MINIZIP OR
   NOT TARGET PkgConfig::LIBELF OR NOT TARGET PkgConfig::UPDATE_YAML)
  message(STATUS "Nightcap: the updater needs libcurl, OpenSSL, nlohmann_json, minizip, libelf and libyaml; not built")
  return()
endif()

add_library(nightcap_update STATIC
  background_update_process.cc
  candidate_approval.cc
  client_bundle.cc
  compatibility_catalog.cc
  elf_build_id.cc
  file_digest_record.cc
  http_download.cc
  payload_integrity.cc
  payload_store.cc
  readiness_canary.cc
  roblox_provider.cc
  state_file.cc
  unsafe_latest_runner.cc
  update_config.cc
  update_coordinator.cc
  zip_archive.cc)
add_library(Nightcap::Update ALIAS nightcap_update)
target_include_directories(nightcap_update PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_update
  PUBLIC nlohmann_json::nlohmann_json
  PRIVATE Nightcap::MachO CURL::libcurl OpenSSL::Crypto PkgConfig::MINIZIP PkgConfig::LIBELF PkgConfig::UPDATE_YAML Threads::Threads Nightcap::CompileOptions)
