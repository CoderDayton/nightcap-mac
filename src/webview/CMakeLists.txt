# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

# The WebKitGTK helper process behind WKWebView, from Nightcap 0.x.
set(NIGHTCAP_WEBVIEW AUTO CACHE STRING "WebKitGTK helper for WKWebView: AUTO builds it when found, ON requires it, OFF skips it")
set_property(CACHE NIGHTCAP_WEBVIEW PROPERTY STRINGS AUTO ON OFF)
if(NIGHTCAP_WEBVIEW STREQUAL "OFF" OR NOT TARGET Nightcap::WebViewLauncher)
  if(NIGHTCAP_WEBVIEW STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_WEBVIEW=ON needs libcurl for the web view launcher")
  endif()
  return()
endif()

find_package(PkgConfig QUIET)
find_package(nlohmann_json QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(GTK4 QUIET IMPORTED_TARGET gtk4)
  pkg_check_modules(WEBKITGTK6 QUIET IMPORTED_TARGET webkitgtk-6.0)
endif()
if(NOT TARGET PkgConfig::GTK4 OR NOT TARGET PkgConfig::WEBKITGTK6 OR NOT TARGET nlohmann_json::nlohmann_json)
  if(NIGHTCAP_WEBVIEW STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_WEBVIEW=ON needs gtk4, webkitgtk-6.0 and nlohmann_json")
  endif()
  return()
endif()

# GLib's cast macros are C casts, and GTK fixes its callbacks' parameters.
add_library(nightcap_webview_helper_policy STATIC webview_helper_policy.cc)
add_library(Nightcap::WebViewHelperPolicy ALIAS nightcap_webview_helper_policy)
target_include_directories(nightcap_webview_helper_policy PUBLIC "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_webview_helper_policy
  PUBLIC PkgConfig::WEBKITGTK6 nlohmann_json::nlohmann_json
  PRIVATE Nightcap::CompileOptions)
target_compile_options(nightcap_webview_helper_policy PRIVATE -Wno-old-style-cast)

# Beside nightcap, where FindHelperProgram looks.
add_executable(nightcap_webview_helper nightcap_webview_helper.cc)
set_target_properties(nightcap_webview_helper PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/run")
target_link_libraries(nightcap_webview_helper PRIVATE
  Nightcap::WebViewLauncher
  Nightcap::WebViewHelperPolicy
  Nightcap::RuntimeSupport
  Nightcap::Network
  Nightcap::CompileOptions
  PkgConfig::GTK4
  PkgConfig::WEBKITGTK6)
target_compile_options(nightcap_webview_helper PRIVATE -Wno-old-style-cast -Wno-unused-parameter)
