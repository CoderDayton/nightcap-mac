# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(nightcap-darwin-tbd main.cc)
target_link_libraries(nightcap-darwin-tbd PRIVATE
  Nightcap::Darwin
  Nightcap::CompileOptions)
