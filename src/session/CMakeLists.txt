# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# What happens in a game: the client's log, server info, the overlay and Discord.
find_package(nlohmann_json REQUIRED)
add_library(nightcap_session STATIC
  client_log.cc
  game_server.cc
  game_status.cc
  game_watch.cc
  geo.cc
  hud_layout.cc
  join_log.cc
  live_config.cc
  overlay_config.cc
  ping.cc
  server_history.cc
  server_ping.cc
  server_status.cc
  session_stats.cc
  studio_experiences.cc
  studio_recent.cc)
add_library(Nightcap::GameSession ALIAS nightcap_session)
target_include_directories(nightcap_session PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_session
  PUBLIC Nightcap::Config Nightcap::RuntimeSupport
  PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)

# Discord's place names come over the shared HTTP client.
if(NOT NIGHTCAP_CURL STREQUAL "OFF")
  find_package(CURL QUIET)
endif()
if(TARGET CURL::libcurl)
  target_sources(nightcap_session PRIVATE discord_presence.cc)
  target_compile_definitions(nightcap_session PUBLIC NIGHTCAP_HAS_DISCORD_RPC NIGHTCAP_HAS_ONLINE_LOOKUPS)
  target_link_libraries(nightcap_session PUBLIC Nightcap::Network)
else()
  message(STATUS "Nightcap: Discord and the overlay's location lookup need libcurl; not built")
endif()

find_package(SDL3 CONFIG QUIET)
find_package(SDL3_ttf CONFIG QUIET)
find_package(Fontconfig QUIET)
if(TARGET Nightcap::Graphics AND TARGET SDL3::SDL3 AND TARGET SDL3_ttf::SDL3_ttf AND TARGET Fontconfig::Fontconfig)
  target_sources(nightcap_session PRIVATE hud_raster.cc overlay_switches.cc overlay_text.cc server_info_overlay.cc)
  target_compile_definitions(nightcap_session PUBLIC NIGHTCAP_HAS_SERVER_INFO_OVERLAY)
  target_link_libraries(nightcap_session
    PUBLIC Nightcap::Overlay
    PRIVATE SDL3::SDL3 SDL3_ttf::SDL3_ttf Fontconfig::Fontconfig)
else()
  message(STATUS "Nightcap: the server-info overlay needs SDL3_ttf and fontconfig; not built")
endif()
