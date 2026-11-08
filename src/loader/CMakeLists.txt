# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

find_package(Threads REQUIRED)

add_library(nightcap_loader STATIC
  linker.cc
  mapped_file.cc
  mapped_file.h
  path_resolution.cc
  path_resolution.h
  segment_mapping.cc
  segment_mapping.h
  thread_locals.cc
  thread_locals.h
  unbound_stubs.cc
  unbound_stubs.h)
add_library(Nightcap::Loader ALIAS nightcap_loader)

target_include_directories(nightcap_loader PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_loader
  PUBLIC Nightcap::MachO
  PRIVATE Nightcap::CompileOptions Threads::Threads)
