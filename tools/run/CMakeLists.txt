# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(nlohmann_json REQUIRED)

add_library(nightcap_client_patches STATIC
  patches/client/back_button.cc
  patches/client/crash_reporter.cc
  patches/client/fflags_trace.cc
  patches/client/self_update.cc
  patches/client/title_bar.cc
  patches/core/check.cc
  patches/core/image.cc
  patches/core/install.cc
  patches/core/pattern.cc
  patches/graphics/frm_profile.cc
  patches/graphics/render_scale.cc
  patches/graphics/legacy_textures.cc
  patches/graphics/sky.cc
  patches/network/http_failure_body.cc
  patches/network/quic_ping.cc
  patches/vr/app.cc
  patches/vr/device.cc
  msaa_flags.cc
  thumbnail_flags.cc
  update_prompt.cc
  vr_flags.cc)
target_include_directories(nightcap_client_patches PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nightcap_client_patches PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)

add_executable(nightcap main.cc account_switch.cc client_flags.cc cookie_storage.cc)
target_link_libraries(nightcap PRIVATE
  nightcap_client_patches
  Nightcap::Darwin
  Nightcap::Auth
  Nightcap::Loader
  Nightcap::Config
  Nightcap::RuntimeSupport
  Nightcap::Diagnostics
  Nightcap::Desktop
  Nightcap::Replacements
  Nightcap::CustomFont
  Nightcap::Graphics
  Nightcap::Perf
  Nightcap::Network
  Nightcap::GameSession
  Nightcap::CompileOptions)
# With the updater built, nightcap alone runs the installed client.
if(TARGET Nightcap::UpdateClient AND TARGET Nightcap::Update)
  target_link_libraries(nightcap PRIVATE Nightcap::UpdateClient)
  target_compile_definitions(nightcap PRIVATE
    NIGHTCAP_HAS_UPDATER
    NIGHTCAP_DEFAULT_SYSTEM_ROOT="${CMAKE_BINARY_DIR}/darwin-root")
endif()
# A plain nightcap opens the launcher only when nightcap_launcher has its window, not only the dialogs.
if(TARGET nightcap_launcher AND NIGHTCAP_UI_SETTINGS)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_LAUNCHER)
endif()
if(TARGET Nightcap::TextureOverride AND TARGET Nightcap::Metal)
  target_link_libraries(nightcap PRIVATE Nightcap::TextureOverride)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_TEXTURE_OVERRIDES)
endif()
if(TARGET Nightcap::DesktopGio)
  target_link_libraries(nightcap PRIVATE Nightcap::DesktopGio)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_DESKTOP_GIO)
endif()
if(TARGET Nightcap::NetworkGio)
  target_link_libraries(nightcap PRIVATE Nightcap::NetworkGio)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_NETWORK_GIO)
endif()
if(TARGET Nightcap::SettingsSky)
  target_link_libraries(nightcap PRIVATE Nightcap::SettingsSky)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_SKY_PACK)
endif()
if(TARGET Nightcap::Vr AND TARGET Nightcap::Metal)
  target_sources(nightcap PRIVATE vr_launch.cc)
  target_link_libraries(nightcap PRIVATE Nightcap::Vr Nightcap::Metal nlohmann_json::nlohmann_json)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_VR)
endif()
