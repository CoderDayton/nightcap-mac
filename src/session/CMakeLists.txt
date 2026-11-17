# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

# What happens in a game: the client's log, server info, the overlay and Discord.
find_package(nlohmann_json REQUIRED)
add_library(nightcap_session STATIC client_log.cc server_info.cc)
add_library(Nightcap::GameSession ALIAS nightcap_session)
target_include_directories(nightcap_session PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_session
  PUBLIC Nightcap::Config Nightcap::RuntimeSupport
  PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)

# Discord's place names and the overlay's server location come over libcurl.
if(NOT NIGHTCAP_CURL STREQUAL "OFF")
  find_package(CURL QUIET)
endif()
if(NOT TARGET CURL::libcurl)
  message(STATUS "Nightcap: Discord and the server-info overlay need libcurl; not built")
  return()
endif()
target_sources(nightcap_session PRIVATE https_json.cc discord_presence.cc)
target_compile_definitions(nightcap_session PUBLIC NIGHTCAP_HAS_DISCORD_RPC)
target_link_libraries(nightcap_session PRIVATE CURL::libcurl)

find_package(SDL3_ttf CONFIG QUIET)
find_package(Fontconfig QUIET)
if(TARGET Nightcap::Graphics AND TARGET SDL3_ttf::SDL3_ttf AND TARGET Fontconfig::Fontconfig)
  target_sources(nightcap_session PRIVATE server_info_overlay.cc)
  target_compile_definitions(nightcap_session PUBLIC NIGHTCAP_HAS_SERVER_INFO_OVERLAY)
  target_link_libraries(nightcap_session
    PUBLIC Nightcap::Graphics
    PRIVATE SDL3_ttf::SDL3_ttf Fontconfig::Fontconfig)
else()
  message(STATUS "Nightcap: the server-info overlay needs SDL3_ttf and fontconfig; not built")
endif()
