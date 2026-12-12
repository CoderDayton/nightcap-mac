# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(nlohmann_json REQUIRED)

add_library(nightcap_network STATIC
  proxy.cc
  ca_bundle.cc)
add_library(Nightcap::Network ALIAS nightcap_network)
target_include_directories(nightcap_network PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_network
  PUBLIC Nightcap::RuntimeSupport
  PRIVATE OpenSSL::Crypto nlohmann_json::nlohmann_json Nightcap::CompileOptions)

find_package(CURL QUIET)
if(TARGET CURL::libcurl)
  target_sources(nightcap_network PRIVATE http_client.cc)
  target_compile_definitions(nightcap_network PUBLIC NIGHTCAP_HAS_HTTP_CLIENT)
  target_link_libraries(nightcap_network PRIVATE CURL::libcurl)
endif()

find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
  pkg_check_modules(NIGHTCAP_NETWORK_GIO QUIET IMPORTED_TARGET gio-2.0)
endif()
if(TARGET PkgConfig::NIGHTCAP_NETWORK_GIO)
  add_library(nightcap_network_gio STATIC system_proxy_gio.cc)
  add_library(Nightcap::NetworkGio ALIAS nightcap_network_gio)
  target_link_libraries(nightcap_network_gio
    PUBLIC Nightcap::Network PkgConfig::NIGHTCAP_NETWORK_GIO
    PRIVATE Nightcap::CompileOptions)
endif()
