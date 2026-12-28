# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(nlohmann_json REQUIRED)

add_library(nightcap_webview_core STATIC
  protocol.cc
  roblox_url.cc
  hybrid.cc
  navigation_holds.cc
  cookie_sync.cc
  host_environment.cc)
add_library(Nightcap::WebViewCore ALIAS nightcap_webview_core)
target_include_directories(nightcap_webview_core
  PUBLIC "${PROJECT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nightcap_webview_core PRIVATE Nightcap::RuntimeSupport nlohmann_json::nlohmann_json Nightcap::CompileOptions)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(Threads REQUIRED)
  add_library(nightcap_webview_host STATIC
    host.cc
    channel.cc
    privileges.cc
    panel/display.cc
    panel/keymap.cc
    panel/requests.cc
    panel/surface.cc
    panel/transfers.cc
    panel/wire.cc)
  add_library(Nightcap::WebViewHost ALIAS nightcap_webview_host)
  target_include_directories(nightcap_webview_host
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(nightcap_webview_host
    PUBLIC Nightcap::WebViewCore Nightcap::RuntimeSupport
    PRIVATE Threads::Threads Nightcap::CompileOptions)
endif()

set(NIGHTCAP_WEBVIEW AUTO CACHE STRING "WebKitGTK web view helper: AUTO builds it when found, ON requires it, OFF skips it")
set_property(CACHE NIGHTCAP_WEBVIEW PROPERTY STRINGS AUTO ON OFF)
if(NOT NIGHTCAP_WEBVIEW STREQUAL "OFF" AND TARGET Nightcap::WebViewHost)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    if(NIGHTCAP_WEBVIEW STREQUAL "ON")
      pkg_check_modules(NIGHTCAP_WEBKIT REQUIRED IMPORTED_TARGET gtk4 webkitgtk-6.0)
    else()
      pkg_check_modules(NIGHTCAP_WEBKIT QUIET IMPORTED_TARGET gtk4 webkitgtk-6.0)
    endif()
  elseif(NIGHTCAP_WEBVIEW STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_WEBVIEW=ON needs pkg-config")
  endif()
  if(TARGET PkgConfig::NIGHTCAP_WEBKIT)
    add_executable(nightcap_webview_helper
      helper/main.cc
      helper/surface.cc
      helper/panel_input.cc
      helper/session.cc
      helper/policy.cc
      helper/bridge.cc
      helper/challenge_page.cc
      helper/link.cc)
    target_include_directories(nightcap_webview_helper PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(nightcap_webview_helper PRIVATE
      Nightcap::WebViewHost Nightcap::Network Nightcap::RuntimeSupport PkgConfig::NIGHTCAP_WEBKIT Nightcap::CompileOptions)
    set_target_properties(nightcap_webview_helper PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/run")
  endif()
elseif(NIGHTCAP_WEBVIEW STREQUAL "ON")
  message(FATAL_ERROR "NIGHTCAP_WEBVIEW=ON needs Linux")
endif()
