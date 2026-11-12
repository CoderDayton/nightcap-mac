# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

# config.yaml: settings, loading, editing and the first-run file, from Nightcap 0.x.
find_package(PkgConfig REQUIRED)
pkg_check_modules(YAML REQUIRED IMPORTED_TARGET yaml-0.1)
find_package(nlohmann_json REQUIRED)

add_library(nightcap_config STATIC settings.cc load.cc store.cc editor.cc bootstrap.cc fflags_file.cc
  client_settings.cc)
add_library(Nightcap::Config ALIAS nightcap_config)
target_include_directories(nightcap_config PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_config
  PUBLIC Nightcap::RuntimeSupport
  PRIVATE PkgConfig::YAML nlohmann_json::nlohmann_json Nightcap::CompileOptions)
# libyaml hands back unsigned char strings.
target_compile_options(nightcap_config PRIVATE -Wno-old-style-cast)
