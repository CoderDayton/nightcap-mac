# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

add_executable(nightcap-loader-probe main.cc)
target_link_libraries(nightcap-loader-probe PRIVATE
  Nightcap::Darwin
  Nightcap::Loader
  Nightcap::CompileOptions)
