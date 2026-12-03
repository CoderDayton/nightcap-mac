# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(file_transaction_test runtime/file_transaction_test.cc)
target_link_libraries(file_transaction_test PRIVATE
  Nightcap::RuntimeSupport Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(file_transaction_test)

add_executable(settings_config_test
  settings/schema_test.cc
  settings/config_editor_test.cc
  settings/config_rules_test.cc
  settings/config_history_test.cc
  settings/config_race_test.cc)
target_link_libraries(settings_config_test PRIVATE
  Nightcap::Settings Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(settings_config_test)

add_executable(settings_fflags_test
  settings/fflags/catalogue_test.cc
  settings/fflags/editor_test.cc
  settings/fflags/property_test.cc)
target_include_directories(settings_fflags_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(settings_fflags_test PRIVATE
  Nightcap::Settings nlohmann_json::nlohmann_json Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(settings_fflags_test)

add_executable(settings_services_test settings/services_test.cc settings/roblox_updates_test.cc)
target_link_libraries(settings_services_test PRIVATE
  Nightcap::Settings Nightcap::Instance Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(settings_services_test)

add_executable(settings_replacements_test settings/replacements_test.cc)
target_link_libraries(settings_replacements_test PRIVATE
  Nightcap::Replacements Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(settings_replacements_test)

if(TARGET Nightcap::SettingsGpus)
  add_executable(settings_gpus_test settings/vulkan_gpus_test.cc)
  target_link_libraries(settings_gpus_test PRIVATE
    Nightcap::SettingsGpus Nightcap::CompileOptions GTest::gtest_main)
  gtest_discover_tests(settings_gpus_test)
endif()

if(TARGET Nightcap::SettingsFont)
  add_executable(settings_font_test settings/font_test.cc)
  target_link_libraries(settings_font_test PRIVATE
    Nightcap::SettingsFont Nightcap::CompileOptions GTest::gtest_main)
  gtest_discover_tests(settings_font_test)
endif()

if(TARGET Nightcap::SettingsSky)
  pkg_check_modules(MINIZIP REQUIRED IMPORTED_TARGET minizip)
  add_executable(settings_sky_test
    settings/sky_pick_test.cc
    settings/sky_store_test.cc
    settings/sky_import_test.cc
    settings/sky_crash_test.cc
    settings/sky_preview_test.cc)
  target_include_directories(settings_sky_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
  target_link_libraries(settings_sky_test PRIVATE
    Nightcap::SettingsSky Nightcap::TextureOverride PkgConfig::MINIZIP Nightcap::CompileOptions GTest::gtest_main)
  gtest_discover_tests(settings_sky_test)
endif()

if(TARGET Nightcap::SettingsUpdates)
  add_executable(settings_updates_test settings/update_validator_test.cc)
  target_link_libraries(settings_updates_test PRIVATE
    Nightcap::SettingsUpdates Nightcap::CompileOptions GTest::gtest_main)
  gtest_discover_tests(settings_updates_test)
endif()
