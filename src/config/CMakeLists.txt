# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# config.yaml: settings, loading, editing and the first-run file, from Nightcap 0.x.
find_package(PkgConfig REQUIRED)
pkg_check_modules(YAML REQUIRED IMPORTED_TARGET yaml-0.1)
find_package(nlohmann_json REQUIRED)

add_library(nightcap_config STATIC settings.cc load.cc client_settings.cc yaml_tree.cc yaml_document.cc
  config_file.cc fflags.cc bootstrap.cc cross_keys.cc key_table.cc bindable_keys.cc
  theme_sync.cc)
add_library(Nightcap::Config ALIAS nightcap_config)
target_include_directories(nightcap_config PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_config
  PUBLIC Nightcap::RuntimeSupport Nightcap::Perf Nightcap::Network
  PRIVATE PkgConfig::YAML nlohmann_json::nlohmann_json Nightcap::CompileOptions)
set(NIGHTCAP_DISCORD_APPLICATION_ID "1549428231927500843" CACHE STRING
  "Discord application ID baked into Nightcap Rich Presence releases")
if(NOT NIGHTCAP_DISCORD_APPLICATION_ID STREQUAL "" AND NOT NIGHTCAP_DISCORD_APPLICATION_ID MATCHES "^[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]?[0-9]?[0-9]?$")
  message(FATAL_ERROR "NIGHTCAP_DISCORD_APPLICATION_ID must be empty or a Discord snowflake")
endif()
target_compile_definitions(nightcap_config PRIVATE
  "NIGHTCAP_DISCORD_APPLICATION_ID=\"${NIGHTCAP_DISCORD_APPLICATION_ID}\"")
# libyaml hands back unsigned char strings.
target_compile_options(nightcap_config PRIVATE -Wno-old-style-cast)
