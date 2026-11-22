# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(nightcap-macho-inspect main.cc)
target_link_libraries(nightcap-macho-inspect PRIVATE
  Nightcap::MachO
  Nightcap::CompileOptions)
