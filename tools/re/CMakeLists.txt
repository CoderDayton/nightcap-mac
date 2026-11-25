# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

if(BUILD_TESTING)
  find_program(NIGHTCAP_PYTHON NAMES python3 python)
  if(NIGHTCAP_PYTHON)
    add_test(NAME re_vr_offsets
      COMMAND "${NIGHTCAP_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_vr_offsets.py")
    set_tests_properties(re_vr_offsets PROPERTIES TIMEOUT 300)
  endif()
endif()
