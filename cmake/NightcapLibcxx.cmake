# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# Builds the client's /usr/lib/libc++.1.dylib from pinned LLVM sources:
# libc++ with libc++abi and libunwind linked in, as x86-64 Mach-O, against
# Apple's open-source headers and Nightcap's libSystem.tbd. The sources are
# fetched at configure into NIGHTCAP_LLVM_SOURCE_DIR (a sparse, shallow clone),
# unless that directory already holds the llvm-project release sources.
#
# Sets NIGHTCAP_LIBCXX_FOUND. When it is TRUE:
#   NIGHTCAP_DARWIN_ROOT     system root holding usr/lib/libc++.1.dylib
#   NIGHTCAP_DARWIN_SDK      the sysroot, with flags.txt and usr/lib/libSystem.tbd
#   NIGHTCAP_LIBCXX_INCLUDE  libc++'s headers, for Mach-O C++ fixtures
#   target nightcap_libcxx   builds the dylib

option(NIGHTCAP_BUILD_LIBCXX "Build the Mach-O libc++ (clang, ld64.lld, git, network on first configure)" ON)
set(NIGHTCAP_LLVM_SOURCE_DIR "$ENV{HOME}/.cache/nightcap-llvm/src" CACHE PATH "Sparse llvm-project clone")

set(NIGHTCAP_LIBCXX_FOUND FALSE)
set(_llvm_tag llvmorg-23.1.4)
set(_llvm_commit 7a941dfb2877a0b8cf30323fefa85ad019e0b0f5)
set(_llvm_paths cmake libc libcxx libcxxabi libunwind llvm/cmake llvm/utils/llvm-lit runtimes third-party/benchmark)
set(_darwin_gen "${PROJECT_SOURCE_DIR}/tools/darwin-gen/darwin_gen.py")

function(_nightcap_libcxx_disable why)
  message(STATUS "Mach-O libc++ disabled: ${why}")
endfunction()

function(_nightcap_fetch_llvm out_ok)
  set(${out_ok} FALSE PARENT_SCOPE)
  set(src "${NIGHTCAP_LLVM_SOURCE_DIR}")
  # A packager's offline copy of the release sources.
  if(NOT EXISTS "${src}/.git" AND EXISTS "${src}/runtimes/CMakeLists.txt")
    file(STRINGS "${src}/cmake/Modules/LLVMVersion.cmake" parts REGEX "set\\(LLVM_VERSION_(MAJOR|MINOR|PATCH) ")
    string(REGEX REPLACE "[^;]*LLVM_VERSION_[A-Z]+ ([0-9]+)\\)" "\\1" parts "${parts}")
    string(REPLACE ";" "." version "${parts}")
    if(NOT "llvmorg-${version}" STREQUAL _llvm_tag)
      message(FATAL_ERROR "${src} holds LLVM ${version}, not ${_llvm_tag}")
    endif()
    set(${out_ok} TRUE PARENT_SCOPE)
    return()
  endif()
  if(NOT GIT_FOUND)
    _nightcap_libcxx_disable("needs git to fetch ${_llvm_tag}")
    return()
  endif()
  if(NOT EXISTS "${src}/.git")
    message(STATUS "Fetching ${_llvm_tag} into ${src}")
    execute_process(
      COMMAND "${GIT_EXECUTABLE}" -c advice.detachedHead=false clone -q --depth 1 --branch ${_llvm_tag}
              --filter=blob:none --sparse https://github.com/llvm/llvm-project.git "${src}"
      RESULT_VARIABLE rc ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
      _nightcap_libcxx_disable("cloning llvm-project failed: ${err}")
      return()
    endif()
  endif()
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${src}" rev-parse HEAD
                  OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT head STREQUAL _llvm_commit)
    message(FATAL_ERROR "${src} is at ${head}, not ${_llvm_tag} (${_llvm_commit}); remove it to refetch")
  endif()
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${src}" sparse-checkout set ${_llvm_paths}
                  RESULT_VARIABLE rc ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    _nightcap_libcxx_disable("sparse checkout failed: ${err}")
    return()
  endif()
  set(${out_ok} TRUE PARENT_SCOPE)
endfunction()

if(NOT NIGHTCAP_BUILD_LIBCXX)
  return()
endif()
find_package(Git QUIET)
find_package(Python3 3.11 COMPONENTS Interpreter QUIET)
find_program(NIGHTCAP_CLANGXX NAMES clang++)
if(NOT NIGHTCAP_MACHO_FIXTURES_FOUND OR NOT NIGHTCAP_CLANGXX OR NOT Python3_Interpreter_FOUND)
  _nightcap_libcxx_disable("needs clang, clang++, ld64.lld and Python 3.11")
  return()
endif()

# Apple's headers, which darwin_gen.py also reads.
execute_process(COMMAND "${Python3_EXECUTABLE}" -I "${_darwin_gen}" fetch
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  _nightcap_libcxx_disable("darwin_gen.py fetch failed: ${err}")
  return()
endif()
_nightcap_fetch_llvm(fetched)
if(NOT fetched)
  return()
endif()

set(NIGHTCAP_DARWIN_SDK "${CMAKE_BINARY_DIR}/darwin-sdk")
set(NIGHTCAP_DARWIN_ROOT "${CMAKE_BINARY_DIR}/darwin-root")
set(_libcxx_build "${CMAKE_BINARY_DIR}/libcxx")
set(NIGHTCAP_LIBCXX_INCLUDE "${_libcxx_build}/include/c++/v1")
set(NIGHTCAP_LIBCXX_DYLIB "${NIGHTCAP_DARWIN_ROOT}/usr/lib/libc++.1.dylib")

file(GLOB _sysroot_headers CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/tools/darwin-gen/sysroot/*.h")
add_custom_command(
  OUTPUT "${NIGHTCAP_DARWIN_SDK}/flags.txt"
  COMMAND "${Python3_EXECUTABLE}" -I "${_darwin_gen}" sysroot "${NIGHTCAP_DARWIN_SDK}"
  DEPENDS "${_darwin_gen}" "${PROJECT_SOURCE_DIR}/tools/darwin-gen/spec.toml" ${_sysroot_headers}
  COMMENT "Writing the Darwin sysroot"
  VERBATIM)
add_custom_command(
  OUTPUT "${NIGHTCAP_DARWIN_SDK}/usr/lib/libSystem.tbd"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${NIGHTCAP_DARWIN_SDK}/usr/lib"
  COMMAND nightcap-darwin-tbd > "${NIGHTCAP_DARWIN_SDK}/usr/lib/libSystem.tbd"
  DEPENDS nightcap-darwin-tbd
  COMMENT "Generating the sysroot's libSystem.tbd")
add_custom_target(nightcap_darwin_sdk
  DEPENDS "${NIGHTCAP_DARWIN_SDK}/flags.txt" "${NIGHTCAP_DARWIN_SDK}/usr/lib/libSystem.tbd")

# try_compile builds static libraries (see the toolchain), so library probes
# would all pass; none of these exist on Darwin.
set(_absent_libs)
foreach(lib C_LIB DL_LIB GCC_LIB GCC_S_LIB PTHREAD_LIB)
  list(APPEND _absent_libs -DLIBCXXABI_HAS_${lib}=OFF -DLIBUNWIND_HAS_${lib}=OFF)
endforeach()

include(ExternalProject)
ExternalProject_Add(nightcap_libcxx
  SOURCE_DIR "${NIGHTCAP_LLVM_SOURCE_DIR}/runtimes"
  BINARY_DIR "${_libcxx_build}"
  CMAKE_GENERATOR Ninja
  LIST_SEPARATOR |
  CMAKE_ARGS
    -DCMAKE_TOOLCHAIN_FILE=${PROJECT_SOURCE_DIR}/cmake/NightcapDarwinToolchain.cmake
    -DNIGHTCAP_SDK=${NIGHTCAP_DARWIN_SDK}
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_NAME_DIR=/usr/lib
    -DCMAKE_BUILD_WITH_INSTALL_NAME_DIR=ON
    -DLLVM_ENABLE_RUNTIMES=libcxx|libcxxabi|libunwind
    -DLIBCXX_INCLUDE_TESTS=OFF -DLIBCXXABI_INCLUDE_TESTS=OFF -DLIBUNWIND_INCLUDE_TESTS=OFF
    -DLIBCXX_INCLUDE_BENCHMARKS=OFF
    # The client imports neither.
    -DLIBCXX_ENABLE_FILESYSTEM=OFF -DLIBCXX_ENABLE_TIME_ZONE_DATABASE=OFF
    # One dylib: libc++ with libc++abi and libunwind inside.
    -DLIBCXX_ENABLE_STATIC=OFF -DLIBCXXABI_ENABLE_SHARED=OFF -DLIBUNWIND_ENABLE_SHARED=OFF
    -DLIBCXX_ENABLE_STATIC_ABI_LIBRARY=ON -DLIBCXXABI_USE_LLVM_UNWINDER=ON
    -DLIBCXXABI_ENABLE_STATIC_UNWINDER=ON
    -DLIBCXXABI_STATICALLY_LINK_UNWINDER_IN_SHARED_LIBRARY=ON
    -DLIBCXXABI_STATICALLY_LINK_UNWINDER_IN_STATIC_LIBRARY=ON
    -DLIBCXX_HAS_GCC_S_LIB=OFF ${_absent_libs}
  BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --target cxx
  INSTALL_COMMAND "${CMAKE_COMMAND}" -E copy <BINARY_DIR>/lib/libc++.1.0.dylib "${NIGHTCAP_LIBCXX_DYLIB}"
  BUILD_BYPRODUCTS "${NIGHTCAP_LIBCXX_DYLIB}"
  DEPENDS nightcap_darwin_sdk
  # Relinks after libSystem.tbd changes; a no-op build is quick.
  BUILD_ALWAYS ON
  USES_TERMINAL_BUILD ON)

set(NIGHTCAP_LIBCXX_FOUND TRUE)
