# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# LD_PRELOAD allocation counter for developers; never installed or packaged.
include(CheckLanguage)
check_language(C)
if(NOT CMAKE_C_COMPILER)
  message(STATUS "No C compiler: skipping nightcap_heap_counter")
  return()
endif()
enable_language(C)

find_package(Threads REQUIRED)

add_library(nightcap_heap_counter SHARED heap_counter.c)
set_target_properties(nightcap_heap_counter PROPERTIES
  C_STANDARD 11
  C_VISIBILITY_PRESET hidden)
target_compile_options(nightcap_heap_counter PRIVATE -Wall -Wextra)
target_link_libraries(nightcap_heap_counter PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

if(BUILD_TESTING)
  find_program(NIGHTCAP_PYTHON NAMES python3 python)
  if(NIGHTCAP_PYTHON)
    add_executable(nightcap_alloc_probe alloc_probe.c)
    set_target_properties(nightcap_alloc_probe PROPERTIES C_STANDARD 11)
    target_link_libraries(nightcap_alloc_probe PRIVATE Threads::Threads)
    add_test(NAME perf_heap_counter
      COMMAND "${NIGHTCAP_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/../tests/test_heap_counter.py"
              "$<TARGET_FILE:nightcap_heap_counter>" "$<TARGET_FILE:nightcap_alloc_probe>")
    set_tests_properties(perf_heap_counter PROPERTIES TIMEOUT 120)
  endif()
endif()
