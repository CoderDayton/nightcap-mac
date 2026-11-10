# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

# Builds small x86-64 Mach-O images from C sources for tests, using clang and
# LLVM's ld64.lld. No Apple SDK is needed: fixtures use no system headers and
# leave libSystem symbols to dynamic lookup.
#
# Sets NIGHTCAP_MACHO_FIXTURES_FOUND. When the tools are missing, the fixture
# tests are skipped instead of failing the configure.

find_program(NIGHTCAP_FIXTURE_CC NAMES clang)
find_program(NIGHTCAP_FIXTURE_LD NAMES ld64.lld)

if(NIGHTCAP_FIXTURE_CC AND NIGHTCAP_FIXTURE_LD)
  set(NIGHTCAP_MACHO_FIXTURES_FOUND TRUE)
else()
  set(NIGHTCAP_MACHO_FIXTURES_FOUND FALSE)
  message(STATUS "Mach-O fixtures disabled: need clang and ld64.lld")
endif()

set(NIGHTCAP_FIXTURE_MIN_OS 10.13)
set(_nightcap_fixture_cflags
  --target=x86_64-apple-macos${NIGHTCAP_FIXTURE_MIN_OS}
  -O1 -fno-stack-protector -fno-builtin)
set(_nightcap_fixture_ldflags
  -arch x86_64
  -platform_version macos ${NIGHTCAP_FIXTURE_MIN_OS} ${NIGHTCAP_FIXTURE_MIN_OS}
  -undefined dynamic_lookup)

# nightcap_macho_fixture(<name> SOURCES <c files> OUTPUT <file>
#                        [DYLIB INSTALL_NAME <name>] [LINK <fixture outputs>]
#                        [LDFLAGS <flags>] [CXX] [OBJC [ARC]])
# OBJC compiles Objective-C against no SDK; ARC turns on automatic reference
# counting. CXX compiles C++ against the Mach-O libc++ and the Darwin sysroot
# (NightcapLibcxx.cmake), which must be found.
function(nightcap_macho_fixture name)
  cmake_parse_arguments(ARG "DYLIB;CXX;OBJC;ARC" "OUTPUT;INSTALL_NAME" "SOURCES;LINK;LDFLAGS" ${ARGN})
  set(compiler "${NIGHTCAP_FIXTURE_CC}")
  set(cflags ${_nightcap_fixture_cflags})
  set(ldflags ${_nightcap_fixture_ldflags})
  set(depends)
  if(ARG_CXX)
    set(compiler "${NIGHTCAP_CLANGXX}")
    list(TRANSFORM ldflags REPLACE "^${NIGHTCAP_FIXTURE_MIN_OS}$" 10.15)
    # libc++'s headers wrap the C ones, so they are searched first.
    set(cflags --target=x86_64-apple-macos10.15 -O1 -fno-stack-protector -std=c++20
               -isystem "${NIGHTCAP_LIBCXX_INCLUDE}" "@${NIGHTCAP_DARWIN_SDK}/flags.txt")
    set(depends nightcap_libcxx)
  endif()
  if(ARG_OBJC)
    if(ARG_CXX)
      set(cflags ${cflags} -x objective-c++ -fobjc-exceptions -fobjc-runtime=macosx-10.15)
    else()
      set(cflags ${cflags} -x objective-c -fno-objc-exceptions -fobjc-runtime=macosx-${NIGHTCAP_FIXTURE_MIN_OS})
    endif()
    list(APPEND cflags -fblocks)
    if(ARG_ARC)
      list(APPEND cflags -fobjc-arc)
    else()
      list(APPEND cflags -fno-objc-arc)
    endif()
  endif()
  set(objects)
  foreach(src IN LISTS ARG_SOURCES)
    get_filename_component(stem "${src}" NAME_WE)
    set(obj "${CMAKE_CURRENT_BINARY_DIR}/fixtures/${name}-${stem}.o")
    add_custom_command(
      OUTPUT "${obj}"
      COMMAND "${compiler}" ${cflags}
              -c "${CMAKE_CURRENT_SOURCE_DIR}/${src}" -o "${obj}"
      DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${src}" ${depends}
      COMMENT "Compiling Mach-O fixture ${name}: ${src}"
      VERBATIM)
    list(APPEND objects "${obj}")
  endforeach()

  set(kind_flags -e _main)
  if(ARG_DYLIB)
    set(kind_flags -dylib -install_name "${ARG_INSTALL_NAME}")
  endif()

  add_custom_command(
    OUTPUT "${ARG_OUTPUT}"
    COMMAND "${NIGHTCAP_FIXTURE_LD}" ${ldflags} ${kind_flags}
            ${ARG_LDFLAGS} ${objects} ${ARG_LINK} -o "${ARG_OUTPUT}"
    DEPENDS ${objects} ${ARG_LINK}
    COMMENT "Linking Mach-O fixture ${name}"
    VERBATIM)
  add_custom_target(${name} DEPENDS "${ARG_OUTPUT}")
endfunction()
