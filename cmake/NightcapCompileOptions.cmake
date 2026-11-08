# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

# Warning and hardening flags shared by every Nightcap target.
add_library(nightcap_compile_options INTERFACE)
add_library(Nightcap::CompileOptions ALIAS nightcap_compile_options)

target_compile_options(nightcap_compile_options INTERFACE
  -Wall
  -Wextra
  -Wpedantic
  -Wshadow
  -Wconversion
  -Wsign-conversion
  -Wnon-virtual-dtor
  -Wold-style-cast
  $<$<BOOL:${NIGHTCAP_WARNINGS_AS_ERRORS}>:-Werror>)
