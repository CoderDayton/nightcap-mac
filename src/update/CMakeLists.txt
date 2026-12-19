# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Threads QUIET)
find_package(CURL QUIET)
find_package(OpenSSL QUIET COMPONENTS Crypto)
find_package(nlohmann_json QUIET)
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
  pkg_check_modules(MINIZIP QUIET IMPORTED_TARGET GLOBAL minizip)
  pkg_check_modules(LIBYAML QUIET IMPORTED_TARGET GLOBAL yaml-0.1)
endif()

if(Threads_FOUND AND TARGET nlohmann_json::nlohmann_json)
  include(GNUInstallDirs)
  add_library(nightcap_update_client STATIC client/client.cc)
  add_library(Nightcap::UpdateClient ALIAS nightcap_update_client)
  target_include_directories(nightcap_update_client PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_compile_definitions(nightcap_update_client PRIVATE NIGHTCAP_INSTALL_LIBDIR="${CMAKE_INSTALL_LIBDIR}")
  target_link_libraries(nightcap_update_client
    PUBLIC Nightcap::RuntimeSupport Threads::Threads
    PRIVATE Nightcap::Desktop nlohmann_json::nlohmann_json Nightcap::CompileOptions)
endif()
if(NOT (Threads_FOUND AND TARGET CURL::libcurl AND TARGET OpenSSL::Crypto
        AND TARGET nlohmann_json::nlohmann_json AND TARGET PkgConfig::MINIZIP AND TARGET PkgConfig::LIBYAML))
  message(STATUS "Nightcap: the updater needs libcurl, OpenSSL, nlohmann_json, minizip and libyaml; not built")
  return()
endif()

# curl's own CMake package exports CURL::curl beside the library; it refuses to load in
# later directories when only part of its targets is visible there. Newer curl makes
# CURL::libcurl an alias, which can't be made global, so its real target is.
foreach(imported CURL::libcurl CURL::curl OpenSSL::Crypto nlohmann_json::nlohmann_json Threads::Threads)
  if(NOT TARGET ${imported})
    continue()
  endif()
  get_target_property(real ${imported} ALIASED_TARGET)
  if(real)
    set(imported ${real})
  endif()
  get_target_property(imported_global ${imported} IMPORTED_GLOBAL)
  if(NOT imported_global)
    set_target_properties(${imported} PROPERTIES IMPORTED_GLOBAL TRUE)
  endif()
endforeach()

add_library(nightcap_update STATIC
  io/util.cc
  io/atomic_file.cc
  io/file_lock.cc
  io/zip_archive.cc
  io/tree_hash.cc
  io/elf_build_id.cc
  net/downloader.cc
  core/progress.cc
  core/state_file.cc
  core/update_config.cc
  core/store.cc
  core/run_update.cc
  roblox/catalog.cc
  roblox/payload.cc
  roblox/unpack.cc
  roblox/canary.cc
  roblox/provider.cc
  roblox/studio_product.cc
  nightcap/install_method.cc
  nightcap/release.cc
  nightcap/product.cc)
add_library(Nightcap::Update ALIAS nightcap_update)
target_include_directories(nightcap_update
  PUBLIC "${PROJECT_SOURCE_DIR}/include"
  PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(nightcap_update
  PUBLIC Nightcap::MachO Nightcap::RuntimeSupport
  PRIVATE Nightcap::Network Threads::Threads CURL::libcurl OpenSSL::Crypto nlohmann_json::nlohmann_json
          PkgConfig::MINIZIP PkgConfig::LIBYAML Nightcap::CompileOptions)
