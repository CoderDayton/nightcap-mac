# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

add_library(nightcap_macho STATIC
  byte_reader.h
  try.h
  image.cc
  slice.cc
  symbols.cc
  fixups.cc
  exports.cc)
add_library(Nightcap::MachO ALIAS nightcap_macho)

target_include_directories(nightcap_macho PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_macho PRIVATE Nightcap::CompileOptions)
