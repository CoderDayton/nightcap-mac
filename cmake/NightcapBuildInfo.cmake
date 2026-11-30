# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# Facts about this build for the session log header. The git ones are read at
# every build, not at configure time, so a log never shows a stale commit.
# Run as a script (cmake -P) it writes OUTPUT; included, it adds the target.

if(CMAKE_SCRIPT_MODE_FILE)
  set(commit "unknown")
  set(dirty "unknown")
  set(revision "unknown")
  find_package(Git QUIET)
  # A source tree without .git (the Nix flake) passes its commit in.
  if(GIT_COMMIT MATCHES "^[0-9a-f]+$" AND NOT EXISTS "${SOURCE_DIR}/.git")
    set(commit "${GIT_COMMIT}")
    set(dirty "false")
  endif()
  if(Git_FOUND AND EXISTS "${SOURCE_DIR}/.git")
    execute_process(
      COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
      WORKING_DIRECTORY "${SOURCE_DIR}"
      RESULT_VARIABLE rev_result
      OUTPUT_VARIABLE rev
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET)
    if(rev_result EQUAL 0 AND rev MATCHES "^[0-9a-fA-F]+$")
      string(TOLOWER "${rev}" commit)
      execute_process(
        COMMAND "${GIT_EXECUTABLE}" describe --tags --long --match "v[0-9]*"
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE describe_result
        OUTPUT_VARIABLE describe
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
      # Commits since the latest release tag; unknown without tags.
      if(describe_result EQUAL 0 AND describe MATCHES "-([0-9]+)-g[0-9a-f]+$")
        set(revision "${CMAKE_MATCH_1}")
      endif()
      execute_process(
        COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=normal
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE status_result
        OUTPUT_VARIABLE status
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
      if(status_result EQUAL 0)
        if(status STREQUAL "")
          set(dirty "false")
        else()
          set(dirty "true")
        endif()
      endif()
    endif()
  endif()
  set(text "#define NIGHTCAP_BUILD_REVISION \"${revision}\"
#define NIGHTCAP_BUILD_GIT_COMMIT \"${commit}\"
#define NIGHTCAP_BUILD_GIT_DIRTY \"${dirty}\"
")
  # Rewritten only on a change, so an unchanged tree rebuilds nothing.
  set(previous "")
  if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" previous)
  endif()
  if(NOT previous STREQUAL text)
    file(WRITE "${OUTPUT}" "${text}")
  endif()
  return()
endif()

set(NIGHTCAP_GIT_COMMIT "" CACHE STRING "Commit to report when the source tree has no .git")
set(NIGHTCAP_BUILD_INFO_DIR "${PROJECT_BINARY_DIR}/generated/build_info")
add_custom_target(nightcap_build_info
  COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DGIT_COMMIT=${NIGHTCAP_GIT_COMMIT}
          -DOUTPUT=${NIGHTCAP_BUILD_INFO_DIR}/git_build_info.h
          -P "${CMAKE_CURRENT_LIST_FILE}"
  BYPRODUCTS "${NIGHTCAP_BUILD_INFO_DIR}/git_build_info.h"
  COMMENT ""
  VERBATIM)

set(NIGHTCAP_BUILD_INFO_DEFINITIONS
  "NIGHTCAP_PROJECT_VERSION=\"${PROJECT_VERSION}\""
  "NIGHTCAP_BUILD_TYPE=\"$<CONFIG>\""
  "NIGHTCAP_BUILD_COMPILER=\"${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}\""
  "NIGHTCAP_BUILD_TARGET=\"${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR}\"")
