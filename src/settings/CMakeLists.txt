# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_library(nightcap_settings_backend STATIC
  schema/catalogue.cc
  schema/values.cc
  schema/layout.cc
  config/editor.cc
  config/edits.cc
  config/history.cc
  fflags/catalogue.cc
  fflags/preset.cc
  fflags/search.cc
  fflags/editor/editor.cc
  fflags/editor/preset_ops.cc
  fflags/editor/presets_file.cc
  services/maintenance.cc
  services/devices.cc
  services/roblox_updates.cc
  services/nightcap_updates.cc
  services/updater_process.cc)
add_library(Nightcap::Settings ALIAS nightcap_settings_backend)
target_include_directories(nightcap_settings_backend
  PUBLIC "${PROJECT_SOURCE_DIR}/include"
  PRIVATE "${PROJECT_SOURCE_DIR}/src")
find_package(nlohmann_json REQUIRED)
target_link_libraries(nightcap_settings_backend
  PUBLIC Nightcap::Config Nightcap::RuntimeSupport Nightcap::Instance
  PRIVATE Nightcap::Network Nightcap::Diagnostics nlohmann_json::nlohmann_json Nightcap::CompileOptions)
# Same test as tools/run: the VR tab shows only when nightcap can play in a headset.
if(TARGET Nightcap::Vr AND TARGET Nightcap::Metal)
  target_compile_definitions(nightcap_settings_backend PUBLIC NIGHTCAP_HAS_VR)
endif()

if(TARGET SDL3::SDL3)
  add_library(nightcap_settings_audio STATIC services/sdl_audio_devices.cc)
  add_library(Nightcap::SettingsAudio ALIAS nightcap_settings_audio)
  target_link_libraries(nightcap_settings_audio
    PUBLIC Nightcap::Settings
    PRIVATE SDL3::SDL3 Nightcap::CompileOptions)
else()
  message(STATUS "Nightcap: the settings audio device list needs SDL3; not built")
endif()

if(TARGET Nightcap::VulkanGpus)
  add_library(nightcap_settings_gpus STATIC services/vulkan_gpus.cc)
  add_library(Nightcap::SettingsGpus ALIAS nightcap_settings_gpus)
  target_include_directories(nightcap_settings_gpus PRIVATE "${PROJECT_SOURCE_DIR}/src")
  target_link_libraries(nightcap_settings_gpus
    PUBLIC Nightcap::Settings
    PRIVATE Nightcap::VulkanGpus Nightcap::CompileOptions)
else()
  message(STATUS "Nightcap: the settings GPU list needs Vulkan; not built")
endif()

add_library(nightcap_replacements STATIC services/replacements.cc)
add_library(Nightcap::Replacements ALIAS nightcap_replacements)
target_include_directories(nightcap_replacements PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_replacements PRIVATE Nightcap::CompileOptions)

find_package(Fontconfig QUIET)
find_package(Freetype QUIET)
if(TARGET Fontconfig::Fontconfig AND TARGET Freetype::Freetype)
  add_library(nightcap_settings_font STATIC services/font.cc)
  add_library(Nightcap::SettingsFont ALIAS nightcap_settings_font)
  target_include_directories(nightcap_settings_font PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_link_libraries(nightcap_settings_font
    PRIVATE Nightcap::CustomFont Fontconfig::Fontconfig Freetype::Freetype Nightcap::CompileOptions)
else()
  message(STATUS "Nightcap: the settings font check needs fontconfig and FreeType; not built")
endif()

if(TARGET Nightcap::Update)
  add_library(nightcap_settings_updates STATIC config/update_validator.cc)
  add_library(Nightcap::SettingsUpdates ALIAS nightcap_settings_updates)
  target_link_libraries(nightcap_settings_updates
    PUBLIC Nightcap::Settings
    PRIVATE Nightcap::Update Nightcap::CompileOptions)
else()
  message(STATUS "Nightcap: the settings updates validator needs the updater; not built")
endif()

if(TARGET Nightcap::Update AND TARGET Nightcap::TextureOverride)
  add_library(nightcap_settings_sky STATIC
    sky/faces.cc
    sky/markers.cc
    sky/library.cc
    sky/install.cc
    sky/store.cc
    sky/import.cc
    sky/previews.cc)
  add_library(Nightcap::SettingsSky ALIAS nightcap_settings_sky)
  target_include_directories(nightcap_settings_sky
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/src")
  target_link_libraries(nightcap_settings_sky
    PUBLIC Nightcap::RuntimeSupport
    PRIVATE Nightcap::Instance Nightcap::Update Nightcap::TextureOverride Nightcap::CompileOptions)
else()
  message(STATUS "Nightcap: the sky library needs the updater and libpng; not built")
endif()
