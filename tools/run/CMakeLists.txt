# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(nlohmann_json REQUIRED)

add_library(nightcap_client_patches STATIC
  launch/launch_flags.cc
  player/vr_flags.cc)
target_include_directories(nightcap_client_patches PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nightcap_client_patches PRIVATE nlohmann_json::nlohmann_json Nightcap::CompileOptions)

add_executable(nightcap
  main.cc
  cookie_storage.cc
  mac_libraries.cc
  launch/client.cc
  launch/client_flags.cc
  launch/desktop.cc
  launch/dialogs.cc
  launch/links.cc
  launch/performance.cc
  launch/relaunch.cc
  launch/running.cc
  launch/screen.cc
  launch/session.cc
  launch/start.cc
  launch/trust.cc
  launch/wrapper.cc
  player/account_switch.cc
  player/client_files.cc
  player/live.cc
  player/scene.cc
  player/setup.cc
  studio/client_files.cc
  studio/hub.cc
  studio/instances.cc
  studio/links.cc
  studio/mcp.cc
  studio/setup.cc)
target_link_libraries(nightcap PRIVATE
  nightcap_client_patches
  Nightcap::Darwin
  Nightcap::Auth
  Nightcap::Loader
  Nightcap::Config
  Nightcap::RuntimeSupport
  Nightcap::Diagnostics
  Nightcap::Desktop
  Nightcap::Graphics
  Nightcap::Perf
  Nightcap::Network
  Nightcap::GameSession
  Nightcap::Replacements
  Nightcap::CustomFont
  Nightcap::CompileOptions)
# The Display frame-rate limit asks SDL for the screen's refresh rate.
if(TARGET Nightcap::Platform)
  target_link_libraries(nightcap PRIVATE Nightcap::Platform)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_SDL)
endif()
# With the updater built, nightcap alone runs the installed client.
if(TARGET Nightcap::UpdateClient AND TARGET Nightcap::Update)
  target_sources(nightcap PRIVATE launch/installed.cc)
  target_link_libraries(nightcap PRIVATE Nightcap::UpdateClient)
  target_compile_definitions(nightcap PRIVATE
    NIGHTCAP_HAS_UPDATER
    NIGHTCAP_DEFAULT_SYSTEM_ROOT="${CMAKE_BINARY_DIR}/darwin-root")
endif()
# A plain nightcap opens the launcher only when nightcap_launcher has its window, not only the dialogs.
if(TARGET nightcap_launcher AND NIGHTCAP_UI_SETTINGS)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_LAUNCHER)
endif()
if(TARGET Nightcap::Platform)
  target_link_libraries(nightcap PRIVATE Nightcap::Platform)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_PLATFORM)
endif()
if(TARGET Nightcap::VulkanGpus)
  target_link_libraries(nightcap PRIVATE Nightcap::VulkanGpus)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_VULKAN_GPUS)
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
if(TARGET Nightcap::Vr AND TARGET Nightcap::Metal)
  target_link_libraries(nightcap PRIVATE Nightcap::Vr Nightcap::Metal nlohmann_json::nlohmann_json)
  target_compile_definitions(nightcap PRIVATE NIGHTCAP_HAS_VR)
endif()
