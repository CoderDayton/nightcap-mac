# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

find_package(GTest REQUIRED)
include(GoogleTest)
include(NightcapMachOFixtures)

add_executable(macho_test
  macho/image_test.cc
  macho/fixups_test.cc
  macho/exports_test.cc
  macho/malformed_test.cc)
target_link_libraries(macho_test PRIVATE
  Nightcap::MachO
  Nightcap::CompileOptions
  GTest::gtest_main)
target_include_directories(macho_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(loader_test
  loader/path_resolution_test.cc
  loader/linker_test.cc)
target_link_libraries(loader_test PRIVATE
  Nightcap::Loader
  Nightcap::CompileOptions
  GTest::gtest_main)
# Unit tests reach internal headers such as loader/path_resolution.h.
target_include_directories(loader_test PRIVATE "${PROJECT_SOURCE_DIR}/src")

if(NIGHTCAP_MACHO_FIXTURES_FOUND)
  set(fixture_dir "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
  nightcap_macho_fixture(macho_fixture_dylib
    DYLIB INSTALL_NAME @rpath/libfixture.dylib
    SOURCES macho/fixtures/libfixture.c
    OUTPUT "${fixture_dir}/libfixture.dylib")
  nightcap_macho_fixture(macho_fixture_executable
    SOURCES macho/fixtures/main.c
    LINK "${fixture_dir}/libfixture.dylib"
    LDFLAGS -rpath @executable_path -rpath @loader_path/../lib
    OUTPUT "${fixture_dir}/fixture")
  add_dependencies(macho_fixture_executable macho_fixture_dylib)
  # The same program depending on an absolute install name, for system-root tests.
  nightcap_macho_fixture(macho_fixture_absolute_dylib
    DYLIB INSTALL_NAME /usr/lib/libfixture_absolute.dylib
    SOURCES macho/fixtures/libfixture.c
    OUTPUT "${fixture_dir}/libfixture_absolute.dylib")
  nightcap_macho_fixture(macho_fixture_absolute_executable
    SOURCES macho/fixtures/main.c
    LINK "${fixture_dir}/libfixture_absolute.dylib"
    OUTPUT "${fixture_dir}/fixture_absolute")
  add_dependencies(macho_fixture_absolute_executable macho_fixture_absolute_dylib)
  add_dependencies(macho_test macho_fixture_executable)
  add_dependencies(loader_test macho_fixture_executable macho_fixture_absolute_executable)
  target_compile_definitions(macho_test PRIVATE
    NIGHTCAP_MACHO_FIXTURE_DIR="${fixture_dir}")
  target_compile_definitions(loader_test PRIVATE
    NIGHTCAP_MACHO_FIXTURE_DIR="${fixture_dir}")
endif()

gtest_discover_tests(macho_test)
gtest_discover_tests(loader_test)

# Cross-check against llvm-objdump. Set NIGHTCAP_MACHO_SAMPLES to a list of
# real Mach-O files (for example the client's RobloxPlayer) to include them.
find_program(NIGHTCAP_LLVM_OBJDUMP NAMES llvm-objdump)
find_package(Python3 COMPONENTS Interpreter)
set(NIGHTCAP_MACHO_SAMPLES "" CACHE STRING "Extra Mach-O files to check against llvm-objdump")
if(NIGHTCAP_LLVM_OBJDUMP AND Python3_Interpreter_FOUND AND NIGHTCAP_MACHO_FIXTURES_FOUND)
  add_test(NAME macho_matches_objdump
    COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/macho/compare_with_objdump.py"
            $<TARGET_FILE:nightcap-macho-inspect> "${NIGHTCAP_LLVM_OBJDUMP}"
            "${fixture_dir}/fixture" "${fixture_dir}/libfixture.dylib" ${NIGHTCAP_MACHO_SAMPLES})
endif()
