# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_subdirectory(heap-counter)
if(TARGET Nightcap::Upscale)
  add_subdirectory(upscale-bench)
endif()

if(BUILD_TESTING)
  find_program(NIGHTCAP_PYTHON NAMES python3 python)
  if(NIGHTCAP_PYTHON)
    foreach(name startup_bench bench_compare)
      add_test(NAME perf_${name}
        COMMAND "${NIGHTCAP_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_${name}.py")
      set_tests_properties(perf_${name} PROPERTIES TIMEOUT 300)
    endforeach()
  endif()
endif()
