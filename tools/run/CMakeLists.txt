# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

add_executable(nightcap-run main.cc client_patches.cc)
target_link_libraries(nightcap-run PRIVATE
  Nightcap::Darwin
  Nightcap::Loader
  Nightcap::Config
  Nightcap::RuntimeSupport
  Nightcap::CompileOptions)
