# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# Metal's compiled shaders (AIR, LLVM bitcode in a metallib) to SPIR-V.
add_library(nightcap_air STATIC
  flow.cc
  flow.h
  metallib.cc)
add_library(Nightcap::Air ALIAS nightcap_air)
target_include_directories(nightcap_air PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_air PRIVATE Nightcap::CompileOptions)

# LLVM reads the bitcode. Its shared library is the one mesa already loads.
# Only its C API is used, so the library and headers are found directly: the
# system's first, before one a PATH entry such as Homebrew's would offer.
find_library(NIGHTCAP_LLVM_LIBRARY NAMES LLVM PATHS /usr/lib /usr/lib64 NO_DEFAULT_PATH)
find_library(NIGHTCAP_LLVM_LIBRARY NAMES LLVM)
find_path(NIGHTCAP_LLVM_INCLUDE_DIR llvm-c/BitReader.h PATHS /usr/include NO_DEFAULT_PATH)
find_path(NIGHTCAP_LLVM_INCLUDE_DIR llvm-c/BitReader.h)
if(NOT NIGHTCAP_LLVM_LIBRARY OR NOT NIGHTCAP_LLVM_INCLUDE_DIR)
  message(STATUS "Nightcap: no shared LLVM library; Metal shaders are not translated")
  return()
endif()
message(STATUS "Nightcap: Metal shaders are read with ${NIGHTCAP_LLVM_LIBRARY}")
target_sources(nightcap_air PRIVATE
  module.cc
  module.h
  spirv.cc
  spirv.h
  translate.cc
  translate_calls.cc
  translate_ops.cc
  translate_values.cc
  translator.h)
target_include_directories(nightcap_air SYSTEM PRIVATE "${NIGHTCAP_LLVM_INCLUDE_DIR}")
target_link_libraries(nightcap_air PRIVATE "${NIGHTCAP_LLVM_LIBRARY}")
set_target_properties(nightcap_air PROPERTIES NIGHTCAP_TRANSLATES ON)
target_compile_definitions(nightcap_air PUBLIC NIGHTCAP_HAVE_AIR_TRANSLATOR=1)
