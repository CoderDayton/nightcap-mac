# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# What is drawn over the game, whichever part of Nightcap draws it.
add_library(nightcap_overlay STATIC stack.cc)
add_library(Nightcap::Overlay ALIAS nightcap_overlay)
target_include_directories(nightcap_overlay PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_overlay PUBLIC Nightcap::Graphics PRIVATE Nightcap::CompileOptions)
