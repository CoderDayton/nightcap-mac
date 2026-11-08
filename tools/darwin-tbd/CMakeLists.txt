# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

add_executable(nightcap-darwin-tbd main.cc)
target_link_libraries(nightcap-darwin-tbd PRIVATE
  Nightcap::Darwin
  Nightcap::CompileOptions)
