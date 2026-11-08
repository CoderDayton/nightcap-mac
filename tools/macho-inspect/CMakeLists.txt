# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

add_executable(nightcap-macho-inspect main.cc)
target_link_libraries(nightcap-macho-inspect PRIVATE
  Nightcap::MachO
  Nightcap::CompileOptions)
