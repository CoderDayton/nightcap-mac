# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

if(NOT TARGET SDL3::SDL3)
  return()
endif()

add_library(nightcap_audio STATIC pcm_format.cc device_setting.cc host_audio.cc)
add_library(Nightcap::Audio ALIAS nightcap_audio)
target_include_directories(nightcap_audio PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_audio PRIVATE SDL3::SDL3 Nightcap::CompileOptions)
