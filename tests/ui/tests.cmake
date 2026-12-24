# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

if(NOT TARGET Nightcap::Ui OR NOT NIGHTCAP_UI_SETTINGS)
  return()
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Test QuickTest)
include(ui/sources.cmake)

add_executable(ui_test ${NIGHTCAP_UI_TEST_SOURCES})
set_target_properties(ui_test PROPERTIES AUTOMOC ON)
target_include_directories(ui_test PRIVATE "${PROJECT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ui_test PRIVATE Nightcap::Ui nightcap_uiplugin Qt6::Test Nightcap::CompileOptions GTest::gtest)
# Named as the real one, which the launcher checks.
add_executable(ui_portal_stand_in ui/portal_stand_in.cc)
set_target_properties(ui_portal_stand_in PROPERTIES
  OUTPUT_NAME xdg-desktop-portal RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/portal")
target_link_libraries(ui_portal_stand_in PRIVATE Qt6::DBus Nightcap::CompileOptions)
target_compile_definitions(ui_test PRIVATE NIGHTCAP_PORTAL_STAND_IN="$<TARGET_FILE:ui_portal_stand_in>")
add_dependencies(ui_test ui_portal_stand_in)
gtest_discover_tests(ui_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# The desktop blur test talks to a real compositor when one is given.
find_package(Qt6 6.8 QUIET COMPONENTS WaylandClient)
if(TARGET Wayland::Client)
  target_link_libraries(ui_test PRIVATE Wayland::Client)
  target_compile_definitions(ui_test PRIVATE NIGHTCAP_TEST_WAYLAND=1)
endif()

add_executable(ui_shots ui/shots.cc ui/shot_seed.cc ui/shot_seed.h ui/scratch_backend.h)
target_include_directories(ui_shots PRIVATE "${PROJECT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ui_shots PRIVATE Nightcap::Ui nightcap_uiplugin Qt6::Test Nightcap::CompileOptions)

add_executable(ui_quick_test
  ui/quick/main.cc ui/quick/harness.cc ui/quick/harness.h ui/shot_seed.cc ui/shot_seed.h ui/scratch_backend.h)
set_target_properties(ui_quick_test PROPERTIES AUTOMOC ON)
target_include_directories(ui_quick_test PRIVATE "${PROJECT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(ui_quick_test PRIVATE NIGHTCAP_UI_QUICK_TESTS="${CMAKE_CURRENT_SOURCE_DIR}/ui/quick")
target_link_libraries(ui_quick_test PRIVATE
  Nightcap::Ui nightcap_uiplugin Qt6::Test Qt6::QuickTest Nightcap::CompileOptions)
add_test(NAME ui_quick COMMAND ui_quick_test)
set_tests_properties(ui_quick PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

find_program(NIGHTCAP_QMLLINT qmllint
  HINTS "${NIGHTCAP_QT_QML_ROOT}/../bin" "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}"
  PATH_SUFFIXES lib/qt6/bin lib64/qt6/bin)
if(NIGHTCAP_QMLLINT)
  add_test(NAME ui_qmllint
    COMMAND "${NIGHTCAP_QMLLINT}" --max-warnings 0 -I "${NIGHTCAP_QT_QML_ROOT}"
            "@${NIGHTCAP_UI_QML_IMPORT_ROOT}/.rcc/qmllint/nightcap_ui.rsp")
endif()
