# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(nlohmann_json REQUIRED)

# What is drawn over the game, whichever part of Nightcap draws it.
add_library(nightcap_overlay STATIC
  border.cc canvas.cc editor.cc grid.cc panels.cc path.cc saved.cc slot.cc snap.cc spot.cc stack.cc
  input/feed.cc input/keys.cc input/keys_overlay.cc input/motion.cc input/pad_input.cc
  input/pad_picture.cc input/picture.cc)
add_library(Nightcap::Overlay ALIAS nightcap_overlay)
target_include_directories(nightcap_overlay PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_overlay
  PUBLIC Nightcap::Graphics
  PRIVATE Nightcap::RuntimeSupport nlohmann_json::nlohmann_json Nightcap::CompileOptions)
