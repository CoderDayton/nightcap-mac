# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# Cross-compiles x86-64 Mach-O code with clang and ld64.lld against the
# sysroot `darwin_gen.py sysroot` writes. Pass -DNIGHTCAP_SDK=<that dir>.

set(CMAKE_SYSTEM_NAME Darwin)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_ASM_COMPILER clang)
# 10.15 is the oldest target whose availability markings allow aligned_alloc.
set(triple x86_64-apple-macosx10.15)
set(CMAKE_C_COMPILER_TARGET ${triple})
set(CMAKE_CXX_COMPILER_TARGET ${triple})
set(CMAKE_ASM_COMPILER_TARGET ${triple})
set(CMAKE_OSX_SYSROOT "${NIGHTCAP_SDK}")
set(CMAKE_OSX_DEPLOYMENT_TARGET 10.15)
set(CMAKE_OSX_ARCHITECTURES x86_64)
set(CMAKE_AR llvm-ar)
set(CMAKE_RANLIB llvm-ranlib)
set(CMAKE_NM llvm-nm)
set(CMAKE_STRIP llvm-strip)
set(CMAKE_INSTALL_NAME_TOOL llvm-install-name-tool)
set(CMAKE_LINKER ld64.lld)

# Packaging environments export flags for ELF host builds.
foreach(variable CFLAGS CXXFLAGS CPPFLAGS ASMFLAGS LDFLAGS)
  unset(ENV{${variable}})
endforeach()

# The header search order and defines the sysroot needs.
set(flags "@${NIGHTCAP_SDK}/flags.txt")
set(CMAKE_C_FLAGS_INIT "${flags}")
# Clang 22 reports __has_feature(modules) in C++20, which sends Apple's
# headers to clang's stddef.h out of order.
set(CMAKE_CXX_FLAGS_INIT "${flags} -fno-cxx-modules")
set(CMAKE_ASM_FLAGS_INIT "${flags}")
foreach(kind EXE SHARED MODULE)
  set(CMAKE_${kind}_LINKER_FLAGS_INIT "-fuse-ld=lld")
endforeach()

set(CMAKE_FIND_ROOT_PATH "${NIGHTCAP_SDK}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# Linking a test program would need libSystem before it exists.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
