# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_library(nightcap_desktop STATIC app_menu.cc appearance.cc browser.cc dialog.cc game_shortcut.cc
  link_defaults.cc notification.cc studio_entry.cc)
add_library(Nightcap::Desktop ALIAS nightcap_desktop)
target_include_directories(nightcap_desktop PUBLIC "${PROJECT_SOURCE_DIR}/include")
find_package(Threads REQUIRED)
target_link_libraries(nightcap_desktop
  PUBLIC Nightcap::RuntimeSupport
  PRIVATE Threads::Threads Nightcap::CompileOptions)

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(NIGHTCAP_DESKTOP_GIO QUIET IMPORTED_TARGET gio-2.0 gio-unix-2.0)
endif()
if(TARGET PkgConfig::NIGHTCAP_DESKTOP_GIO)
  add_library(nightcap_desktop_gio STATIC appearance_gio.cc browser_gio.cc files_gio.cc notification_gio.cc)
  add_library(Nightcap::DesktopGio ALIAS nightcap_desktop_gio)
  target_link_libraries(nightcap_desktop_gio
    PUBLIC Nightcap::Desktop
    PRIVATE PkgConfig::NIGHTCAP_DESKTOP_GIO Nightcap::CompileOptions)
  target_compile_options(nightcap_desktop_gio PRIVATE -Wno-old-style-cast)
endif()
