# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# Initial cache for the Mach-O libc++ build (cmake -C). NightcapLibcxxBuild.cmake
# hashes this file, so any change here rebuilds libc++.

set(CMAKE_BUILD_TYPE Release CACHE STRING "")
set(CMAKE_INSTALL_NAME_DIR /usr/lib CACHE STRING "")
set(CMAKE_BUILD_WITH_INSTALL_NAME_DIR ON CACHE BOOL "")
set(LLVM_ENABLE_RUNTIMES "libcxx;libcxxabi;libunwind" CACHE STRING "")
set(LIBCXX_INCLUDE_TESTS OFF CACHE BOOL "")
set(LIBCXXABI_INCLUDE_TESTS OFF CACHE BOOL "")
set(LIBUNWIND_INCLUDE_TESTS OFF CACHE BOOL "")
set(LIBCXX_INCLUDE_BENCHMARKS OFF CACHE BOOL "")
# The client imports neither.
set(LIBCXX_ENABLE_FILESYSTEM OFF CACHE BOOL "")
set(LIBCXX_ENABLE_TIME_ZONE_DATABASE OFF CACHE BOOL "")
# One dylib: libc++ with libc++abi and libunwind inside.
set(LIBCXX_ENABLE_STATIC OFF CACHE BOOL "")
set(LIBCXXABI_ENABLE_SHARED OFF CACHE BOOL "")
set(LIBUNWIND_ENABLE_SHARED OFF CACHE BOOL "")
set(LIBCXX_ENABLE_STATIC_ABI_LIBRARY ON CACHE BOOL "")
set(LIBCXXABI_USE_LLVM_UNWINDER ON CACHE BOOL "")
set(LIBCXXABI_ENABLE_STATIC_UNWINDER ON CACHE BOOL "")
set(LIBCXXABI_STATICALLY_LINK_UNWINDER_IN_SHARED_LIBRARY ON CACHE BOOL "")
set(LIBCXXABI_STATICALLY_LINK_UNWINDER_IN_STATIC_LIBRARY ON CACHE BOOL "")
set(LIBCXX_HAS_GCC_S_LIB OFF CACHE BOOL "")
# try_compile builds static libraries (see the toolchain), so library probes
# would all pass; none of these exist on Darwin.
foreach(lib C_LIB DL_LIB GCC_LIB GCC_S_LIB PTHREAD_LIB)
  set(LIBCXXABI_HAS_${lib} OFF CACHE BOOL "")
  set(LIBUNWIND_HAS_${lib} OFF CACHE BOOL "")
endforeach()
