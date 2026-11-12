# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

# Sky packs need no GTK; Settings installs them.
if(TARGET Nightcap::Update)
  add_library(nightcap_sky_pack STATIC sky_pack.cc)
  add_library(Nightcap::SkyPack ALIAS nightcap_sky_pack)
  target_include_directories(nightcap_sky_pack PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_link_libraries(nightcap_sky_pack PRIVATE Nightcap::Update Nightcap::CompileOptions)
endif()

# What Settings shows and how each row maps to config.yaml; no GTK.
find_package(nlohmann_json QUIET)
if(TARGET nlohmann_json::nlohmann_json)
  add_library(nightcap_settings_model STATIC settings_model.cc fflag_presets.cc "${PROJECT_SOURCE_DIR}/src/config/fflags_file.cc")
  add_library(Nightcap::SettingsModel ALIAS nightcap_settings_model)
  target_include_directories(nightcap_settings_model PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_link_libraries(nightcap_settings_model
    PUBLIC Nightcap::Config
    PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)
endif()

# Nightcap's own windows, from Nightcap 0.x. Each is its own program.
set(NIGHTCAP_UI "AUTO" CACHE STRING "Build the GTK dialogs and settings: AUTO, ON or OFF")
set_property(CACHE NIGHTCAP_UI PROPERTY STRINGS AUTO ON OFF)
if(NIGHTCAP_UI STREQUAL "OFF")
  return()
endif()

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(LIBADWAITA QUIET IMPORTED_TARGET "libadwaita-1>=1.6")
endif()
if(NOT TARGET PkgConfig::LIBADWAITA)
  if(NIGHTCAP_UI STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_UI=ON needs libadwaita-1 1.6 or newer")
  endif()
  return()
endif()

# Beside nightcap-run, where FindHelperProgram looks. GLib's cast macros are
# C casts.
add_executable(nightcap_failure_dialog failure_dialog.cc)
set_target_properties(nightcap_failure_dialog PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/run")
target_include_directories(nightcap_failure_dialog PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_failure_dialog PRIVATE PkgConfig::LIBADWAITA Nightcap::CompileOptions)
target_compile_options(nightcap_failure_dialog PRIVATE -Wno-old-style-cast)

# Settings lists SDL's audio devices and reads fonts with fontconfig.
pkg_check_modules(FONTCONFIG QUIET IMPORTED_TARGET fontconfig)
if(TARGET Nightcap::SettingsModel AND TARGET Nightcap::SkyPack AND TARGET Nightcap::CustomFont AND
   TARGET Nightcap::Platform AND TARGET PkgConfig::FONTCONFIG)
  add_executable(nightcap_settings settings_window.cc fflag_editor.cc)
  set_target_properties(nightcap_settings PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/run")
  # The window icon header src/platform generates.
  target_include_directories(nightcap_settings PRIVATE "${PROJECT_BINARY_DIR}/generated/platform")
  target_link_libraries(nightcap_settings PRIVATE
    Nightcap::SettingsModel
    Nightcap::SkyPack
    Nightcap::CustomFont
    Nightcap::RuntimeSupport
    PkgConfig::LIBADWAITA
    PkgConfig::FONTCONFIG
    SDL3::SDL3
    Nightcap::CompileOptions)
  target_compile_options(nightcap_settings PRIVATE -Wno-old-style-cast)
elseif(NIGHTCAP_UI STREQUAL "ON")
  message(FATAL_ERROR "NIGHTCAP_UI=ON: Settings needs SDL3, fontconfig, nlohmann_json and the updater's libraries")
endif()
