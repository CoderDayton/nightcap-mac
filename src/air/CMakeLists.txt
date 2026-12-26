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

# LLVM reads the bitcode through its C API. llvm.cc loads the shared library
# privately at run time, never by linking: a driver's own LLVM (llvmpipe) in the
# same process would otherwise bind to ours. The library and headers are found
# directly: the system's first, before one a PATH entry such as Homebrew's would offer.
find_library(NIGHTCAP_LLVM_LIBRARY NAMES LLVM PATHS /usr/lib /usr/lib64 NO_DEFAULT_PATH)
find_library(NIGHTCAP_LLVM_LIBRARY NAMES LLVM)
find_path(NIGHTCAP_LLVM_INCLUDE_DIR llvm-c/BitReader.h PATHS /usr/include NO_DEFAULT_PATH)
find_path(NIGHTCAP_LLVM_INCLUDE_DIR llvm-c/BitReader.h)
if(NOT NIGHTCAP_LLVM_LIBRARY OR NOT NIGHTCAP_LLVM_INCLUDE_DIR)
  message(STATUS "Nightcap: no shared LLVM library; Metal shaders are not translated")
  return()
endif()
file(REAL_PATH "${NIGHTCAP_LLVM_LIBRARY}" _llvm_file)
execute_process(COMMAND "${CMAKE_OBJDUMP}" -p "${_llvm_file}" OUTPUT_VARIABLE _llvm_headers ERROR_QUIET)
if(_llvm_headers MATCHES "SONAME +([^\n]+)")
  set(_llvm_soname "${CMAKE_MATCH_1}")
else()
  get_filename_component(_llvm_soname "${_llvm_file}" NAME)
endif()
# Read by the packages, which can no longer see LLVM among the program's linked libraries.
set(NIGHTCAP_LLVM_SONAME "${_llvm_soname}" CACHE INTERNAL "")
message(STATUS "Nightcap: Metal shaders are read with ${_llvm_soname} (${_llvm_file})")
target_sources(nightcap_air PRIVATE
  llvm.cc
  llvm.h
  module.cc
  module.h
  spirv.cc
  spirv.h
  translate.cc
  translate_calls.cc
  translate_ops.cc
  translate_values.cc
  uniform_blocks.cc
  translator.h)
target_include_directories(nightcap_air SYSTEM PRIVATE "${NIGHTCAP_LLVM_INCLUDE_DIR}")
target_compile_definitions(nightcap_air PRIVATE NIGHTCAP_LLVM_SONAME="${_llvm_soname}"
                                                NIGHTCAP_LLVM_PATH="${_llvm_file}")
target_link_libraries(nightcap_air PRIVATE ${CMAKE_DL_LIBS})
set_target_properties(nightcap_air PROPERTIES NIGHTCAP_TRANSLATES ON)
target_compile_definitions(nightcap_air PUBLIC NIGHTCAP_HAVE_AIR_TRANSLATOR=1)
