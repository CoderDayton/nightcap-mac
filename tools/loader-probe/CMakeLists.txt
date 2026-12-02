# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(nightcap-loader-probe main.cc)
target_link_libraries(nightcap-loader-probe PRIVATE
  Nightcap::Darwin
  Nightcap::Loader
  nightcap_client_patches
  Nightcap::CompileOptions)
