# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(nlohmann_json REQUIRED)
find_package(Threads REQUIRED)

set(NIGHTCAP_LIBSECRET AUTO CACHE STRING "libsecret for the desktop keyring: AUTO uses it when found, ON requires it, OFF skips it")
set_property(CACHE NIGHTCAP_LIBSECRET PROPERTY STRINGS AUTO ON OFF)
if(NOT NIGHTCAP_LIBSECRET STREQUAL "OFF")
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    if(NIGHTCAP_LIBSECRET STREQUAL "ON")
      pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
    else()
      pkg_check_modules(LIBSECRET QUIET IMPORTED_TARGET libsecret-1)
    endif()
  elseif(NIGHTCAP_LIBSECRET STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_LIBSECRET=ON needs pkg-config")
  endif()
endif()

add_library(nightcap_auth STATIC
  private_file.cc
  keyring.cc
  cookie_jar.cc
  credential.cc)
add_library(Nightcap::Auth ALIAS nightcap_auth)
target_include_directories(nightcap_auth PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_auth
  PUBLIC Threads::Threads
  PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)
if(TARGET PkgConfig::LIBSECRET)
  target_link_libraries(nightcap_auth PRIVATE PkgConfig::LIBSECRET)
  target_compile_definitions(nightcap_auth PRIVATE NIGHTCAP_HAVE_LIBSECRET=1)
endif()
