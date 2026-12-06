# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds the Mach-O libc++, or takes it from the cache when everything the
# build reads is unchanged. Run by NightcapLibcxx.cmake with cmake -P and:
#   SOURCE     llvm-project's runtimes directory
#   BINARY     build directory; the headers land in BINARY/include/c++/v1
#   SDK        the Darwin sysroot (flags.txt, libSystem.tbd)
#   TOOLCHAIN  NightcapDarwinToolchain.cmake
#   OPTIONS    NightcapLibcxxOptions.cmake
#   DYLIB      where libc++.1.dylib goes
#   LLVM_ID    the pinned LLVM tag and commit
#   CACHE_DIR  where built copies are kept; empty keeps none

cmake_minimum_required(VERSION 3.24)

set(include_dir "${BINARY}/include/c++/v1")
set(keep 4)

# The key covers everything the build reads except the pinned sources: the
# tools, this script, the toolchain, the options and the whole sysroot.
set(key_text "${LLVM_ID}\n")
foreach(tool clang clang++ ld64.lld)
  execute_process(COMMAND ${tool} --version OUTPUT_VARIABLE version ERROR_QUIET)
  string(APPEND key_text "${tool}: ${version}\n")
endforeach()
foreach(file "${CMAKE_CURRENT_LIST_FILE}" "${TOOLCHAIN}" "${OPTIONS}")
  file(SHA256 "${file}" sum)
  get_filename_component(name "${file}" NAME)
  string(APPEND key_text "${name} ${sum}\n")
endforeach()
file(GLOB_RECURSE sdk_files LIST_DIRECTORIES false RELATIVE "${SDK}" "${SDK}/*")
list(SORT sdk_files)
foreach(file IN LISTS sdk_files)
  if(file STREQUAL "flags.txt")
    # Names the sysroot by its path, which differs between build directories.
    file(READ "${SDK}/${file}" flags)
    string(REPLACE "${SDK}" "<sdk>" flags "${flags}")
    string(SHA256 sum "${flags}")
  else()
    file(SHA256 "${SDK}/${file}" sum)
  endif()
  string(APPEND key_text "${file} ${sum}\n")
endforeach()
string(SHA256 key "${key_text}")
string(SUBSTRING "${key}" 0 16 key)

set(stamp "${BINARY}/nightcap-key")
if(EXISTS "${stamp}" AND EXISTS "${DYLIB}" AND EXISTS "${include_dir}/__config_site")
  file(READ "${stamp}" built)
  if(built STREQUAL key)
    return()
  endif()
endif()

get_filename_component(dylib_dir "${DYLIB}" DIRECTORY)
file(MAKE_DIRECTORY "${dylib_dir}" "${BINARY}")
set(entry "")
if(CACHE_DIR)
  set(entry "${CACHE_DIR}/${key}")
endif()

if(entry AND EXISTS "${entry}/libc++.1.dylib" AND EXISTS "${entry}/include/__config_site")
  message(STATUS "Mach-O libc++: reusing ${entry}")
  file(REMOVE_RECURSE "${include_dir}")
  file(COPY "${entry}/include/" DESTINATION "${include_dir}")
  file(COPY_FILE "${entry}/libc++.1.dylib" "${DYLIB}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E touch "${entry}/used" ERROR_QUIET)
else()
  # Reconfigure only when the configuration itself changed.
  file(SHA256 "${TOOLCHAIN}" toolchain_sum)
  file(SHA256 "${OPTIONS}" options_sum)
  set(configuration "${toolchain_sum} ${options_sum} ${SDK} ${SOURCE}")
  set(configured "")
  if(EXISTS "${BINARY}/nightcap-configuration" AND EXISTS "${BINARY}/CMakeCache.txt")
    file(READ "${BINARY}/nightcap-configuration" configured)
  endif()
  if(NOT configured STREQUAL configuration)
    file(REMOVE "${BINARY}/CMakeCache.txt")
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -S "${SOURCE}" -B "${BINARY}" -G Ninja -C "${OPTIONS}"
              "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN}" "-DNIGHTCAP_SDK=${SDK}"
      RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "Configuring the Mach-O libc++ failed")
    endif()
    file(WRITE "${BINARY}/nightcap-configuration" "${configuration}")
  endif()
  execute_process(COMMAND "${CMAKE_COMMAND}" --build "${BINARY}" --target cxx RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "Building the Mach-O libc++ failed")
  endif()
  file(COPY_FILE "${BINARY}/lib/libc++.1.0.dylib" "${DYLIB}")

  # Keeping a copy is optional: a cache that can't be written only costs the next build time.
  if(entry AND NOT EXISTS "${entry}")
    string(RANDOM LENGTH 8 tag)
    set(partial "${CACHE_DIR}/.partial-${tag}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_directory "${include_dir}" "${partial}/include"
                    RESULT_VARIABLE rc ERROR_QUIET)
    set(stored FALSE)
    if(rc EQUAL 0)
      execute_process(COMMAND "${CMAKE_COMMAND}" -E copy "${DYLIB}" "${partial}/libc++.1.dylib"
                      RESULT_VARIABLE rc ERROR_QUIET)
      if(rc EQUAL 0)
        # NO_REPLACE fails on directories; a rename onto a copy another build stored first fails anyway.
        file(RENAME "${partial}" "${entry}" RESULT rc)
        if(rc EQUAL 0)
          execute_process(COMMAND "${CMAKE_COMMAND}" -E touch "${entry}/used" ERROR_QUIET)
          set(stored TRUE)
        endif()
      endif()
    endif()
    if(stored)
      message(STATUS "Mach-O libc++: kept in ${entry}")
    else()
      execute_process(COMMAND "${CMAKE_COMMAND}" -E rm -rf "${partial}" ERROR_QUIET)
      message(STATUS "Mach-O libc++: could not keep a copy in ${CACHE_DIR}")
    endif()
  endif()
endif()
file(WRITE "${stamp}" "${key}")

# Keep the most recently used copies.
if(entry)
  file(GLOB entries LIST_DIRECTORIES true "${CACHE_DIR}/*")
  set(dated)
  foreach(dir IN LISTS entries)
    if(EXISTS "${dir}/used")
      file(TIMESTAMP "${dir}/used" time "%s" UTC)
      list(APPEND dated "${time}|${dir}")
    endif()
  endforeach()
  list(SORT dated COMPARE NATURAL ORDER DESCENDING)
  list(LENGTH dated count)
  if(count GREATER keep)
    list(SUBLIST dated ${keep} -1 old)
    foreach(item IN LISTS old)
      string(REGEX REPLACE "^[0-9]+\\|" "" dir "${item}")
      execute_process(COMMAND "${CMAKE_COMMAND}" -E rm -rf "${dir}" ERROR_QUIET)
    endforeach()
  endif()
endif()
