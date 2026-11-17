# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

# Host runtime pieces from Nightcap 0.x.
add_library(nightcap_runtime_support STATIC
  build_info.cc
  command_line.cc
  crash_report_policy.cc
  environment.cc
  external_launch_broker.cc
  failure_dialog.cc
  fleasion.cc
  frame_rate_policy.cc
  game_mode.cc
  helper_program.cc
  host_hardware.cc
  launch_policy.cc
  memory_limit.cc
  network_proxy.cc
  owned_pthread.cc
  paths.cc
  performance_policy.cc
  process_diagnostics.cc
  roblox_cache.cc
  roblox_cookie_jar.cc
  roblox_cookie_store.cc
  roblox_theme.cc
  running_instance.cc
  session_log.cc
  settings_launcher.cc
  single_instance_lock.cc
  support_bundle.cc
  text_file.cc
  texture_memory_policy.cc)
add_library(Nightcap::RuntimeSupport ALIAS nightcap_runtime_support)
target_include_directories(nightcap_runtime_support PUBLIC "${PROJECT_SOURCE_DIR}/include")
# OpenSSL reads Fleasion's CA into its trust bundle.
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(nlohmann_json REQUIRED)
target_link_libraries(nightcap_runtime_support PRIVATE OpenSSL::Crypto nlohmann_json::nlohmann_json Nightcap::CompileOptions)
include(GNUInstallDirs)
set_property(SOURCE helper_program.cc payload_update_preflight.cc APPEND PROPERTY COMPILE_DEFINITIONS
  NIGHTCAP_INSTALL_LIBDIR="${CMAKE_INSTALL_LIBDIR}")

# Keeps the Roblox session in the desktop keyring when auth.use_libsecret is on.
add_executable(nightcap_cookie_helper nightcap_cookie_helper.cc)
target_link_libraries(nightcap_cookie_helper PRIVATE Nightcap::CompileOptions)
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
  pkg_check_modules(COOKIE_LIBSECRET QUIET IMPORTED_TARGET libsecret-1)
endif()
if(TARGET PkgConfig::COOKIE_LIBSECRET)
  target_link_libraries(nightcap_cookie_helper PRIVATE PkgConfig::COOKIE_LIBSECRET)
  target_compile_definitions(nightcap_cookie_helper PRIVATE NIGHTCAP_HAVE_LIBSECRET=1)
endif()
set_target_properties(nightcap_cookie_helper PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/tools/run")
set_property(SOURCE build_info.cc APPEND PROPERTY COMPILE_DEFINITIONS ${NIGHTCAP_BUILD_INFO_DEFINITIONS})
target_include_directories(nightcap_runtime_support PRIVATE "${NIGHTCAP_BUILD_INFO_DIR}")
add_dependencies(nightcap_runtime_support nightcap_build_info)

find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
  pkg_check_modules(GIO QUIET IMPORTED_TARGET gio-2.0)
endif()
if(TARGET PkgConfig::GIO)
  add_library(nightcap_runtime_gio STATIC desktop_browser.cc desktop_notification.cc system_proxy.cc)
  add_library(Nightcap::RuntimeGio ALIAS nightcap_runtime_gio)
  target_link_libraries(nightcap_runtime_gio
    PUBLIC Nightcap::RuntimeSupport PkgConfig::GIO
    PRIVATE Nightcap::CompileOptions)
endif()

# Starts nightcap-updater before a session and in its background.
find_package(nlohmann_json QUIET)
if(TARGET nlohmann_json::nlohmann_json)
  find_package(Threads REQUIRED)
  add_library(nightcap_update_preflight STATIC payload_update_preflight.cc)
  add_library(Nightcap::UpdatePreflight ALIAS nightcap_update_preflight)
  target_link_libraries(nightcap_update_preflight
    PUBLIC Nightcap::RuntimeSupport Threads::Threads
    PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)

  add_library(nightcap_custom_font STATIC custom_font.cc)
  add_library(Nightcap::CustomFont ALIAS nightcap_custom_font)
  target_include_directories(nightcap_custom_font PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_link_libraries(nightcap_custom_font
    PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)
endif()

# The web view launcher parses URLs with libcurl, so it is built only when
# libcurl is found.
find_package(CURL QUIET)
if(NOT TARGET CURL::libcurl)
  return()
endif()

add_library(nightcap_webview_launcher STATIC webview_helper_launcher.cc)
add_library(Nightcap::WebViewLauncher ALIAS nightcap_webview_launcher)
target_include_directories(nightcap_webview_launcher PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_webview_launcher
  PUBLIC CURL::libcurl
  PRIVATE Nightcap::CompileOptions)
