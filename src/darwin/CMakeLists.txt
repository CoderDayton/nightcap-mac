# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

add_library(nightcap_darwin STATIC
  ctype.cc
  errno.cc
  errno.h
  file.cc
  futex.h
  generated/abi.h
  generated/forward.h
  generated/functions.cc
  generated/translate.h
  libsystem.cc
  math.cc
  memory.cc
  resource.cc
  stdio.cc
  net.cc
  registry.h
  stdlib.cc
  string.cc
  sync.cc
  thread.cc)
add_library(Nightcap::Darwin ALIAS nightcap_darwin)

target_include_directories(nightcap_darwin PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_darwin
  PUBLIC Nightcap::Loader
  PRIVATE Nightcap::CompileOptions)
