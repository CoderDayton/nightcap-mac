# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

set(NIGHTCAP_UI "AUTO" CACHE STRING "Build the launcher and dialogs (Qt 6, Kirigami): AUTO, ON or OFF")
set_property(CACHE NIGHTCAP_UI PROPERTY STRINGS AUTO ON OFF)
set(NIGHTCAP_UI_SETTINGS OFF CACHE INTERNAL "nightcap_launcher includes the launcher window")
if(NIGHTCAP_UI STREQUAL "OFF")
  return()
endif()

function(nightcap_ui_missing what)
  if(NIGHTCAP_UI STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_UI=ON needs ${what}")
  endif()
  message(WARNING "Nightcap: nightcap_launcher is not built, so no launcher, failure or progress dialogs; it needs ${what}")
endfunction()

find_package(Qt6 6.8 QUIET COMPONENTS Core DBus Gui Qml Quick QuickControls2 Widgets)
if(NOT Qt6_FOUND)
  nightcap_ui_missing("Qt 6.8 or newer (Core, DBus, Gui, Qml, Quick, QuickControls2, Widgets)")
  return()
endif()
find_file(NIGHTCAP_KIRIGAMI_QMLDIR org/kde/kirigami/qmldir
  HINTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_QML}"
  PATH_SUFFIXES "${QT6_INSTALL_QML}" lib/qt6/qml lib64/qt6/qml lib/qml qml)
if(NOT NIGHTCAP_KIRIGAMI_QMLDIR)
  nightcap_ui_missing("the Kirigami QML module (org.kde.kirigami)")
  return()
endif()
cmake_path(GET NIGHTCAP_KIRIGAMI_QMLDIR PARENT_PATH _qt_qml_root)
cmake_path(GET _qt_qml_root PARENT_PATH _qt_qml_root)
cmake_path(GET _qt_qml_root PARENT_PATH _qt_qml_root)
cmake_path(GET _qt_qml_root PARENT_PATH _qt_qml_root)
set(NIGHTCAP_QT_QML_ROOT "${_qt_qml_root}" CACHE INTERNAL "Folder holding the installed Qt QML modules")
set(_settings_parts Settings SettingsFont SettingsUpdates SettingsAudio)
set(_missing_parts)
foreach(part IN LISTS _settings_parts)
  if(NOT TARGET Nightcap::${part})
    list(APPEND _missing_parts Nightcap::${part})
  endif()
endforeach()
if(_missing_parts)
  list(JOIN _missing_parts ", " _missing_text)
  if(NIGHTCAP_UI STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_UI=ON needs ${_missing_text}")
  endif()
  message(WARNING "Nightcap: nightcap_launcher holds only the dialogs; the launcher window needs ${_missing_text}")
  set(NIGHTCAP_UI_SETTINGS OFF)
else()
  set(NIGHTCAP_UI_SETTINGS ON)
endif()
set(NIGHTCAP_UI_SETTINGS ${NIGHTCAP_UI_SETTINGS} CACHE INTERNAL "nightcap_launcher includes the launcher window")

set(CMAKE_AUTOMOC ON)
qt_policy(SET QTP0001 NEW)
qt_policy(SET QTP0004 NEW)

include(sources.cmake)

set(NIGHTCAP_UI_SOURCES ${NIGHTCAP_UI_DIALOG_SOURCES})
set(NIGHTCAP_UI_QML ${NIGHTCAP_UI_DIALOG_QML})
set(_ui_links Nightcap::RuntimeSupport Nightcap::Desktop Nightcap::Replacements)
if(NIGHTCAP_UI_SETTINGS)
  list(APPEND NIGHTCAP_UI_SOURCES ${NIGHTCAP_UI_SETTINGS_SOURCES})
  list(APPEND NIGHTCAP_UI_QML ${NIGHTCAP_UI_SETTINGS_QML})
  foreach(part IN LISTS _settings_parts)
    list(APPEND _ui_links Nightcap::${part})
  endforeach()
  list(APPEND _ui_links Nightcap::Instance Nightcap::UpdateClient Nightcap::GameSession Nightcap::Auth
    Nightcap::Perf)
  if(TARGET Nightcap::SettingsGpus)
    list(APPEND _ui_links Nightcap::SettingsGpus)
    set(_ui_gpus ON)
  endif()
else()
  list(APPEND NIGHTCAP_UI_SOURCES app/settings_missing.cc)
endif()

set(_qml_paths)
foreach(file IN LISTS NIGHTCAP_UI_QML NIGHTCAP_UI_ICONS)
  string(REGEX REPLACE "^qml/" "" _alias "${file}")
  set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${_alias}")
  list(APPEND _qml_paths "${CMAKE_CURRENT_SOURCE_DIR}/${file}")
endforeach()
set_source_files_properties(qml/Style.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set(_logo "${PROJECT_SOURCE_DIR}/packaging/io.github.CoderDayton.nightcap-mac.svg")
set_source_files_properties("${_logo}" PROPERTIES QT_RESOURCE_ALIAS "logo.svg")
# Studio's tile: the logo in blue, for Studio in the app switch.
set(_studio_logo "${PROJECT_SOURCE_DIR}/packaging/io.github.CoderDayton.nightcap-mac-studio.svg")
set_source_files_properties("${_studio_logo}" PROPERTIES QT_RESOURCE_ALIAS "studio_logo.svg")
# The App icon choices. The default is the installed icon, under its own name.
set(_app_icons)
file(GLOB _app_icon_files CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/packaging/app-icons/*.svg")
foreach(file IN LISTS _app_icon_files ITEMS "${_logo}")
  get_filename_component(_name "${file}" NAME_WE)
  if(file STREQUAL _logo)
    set(_name midnight)
  endif()
  set(_copy "${CMAKE_CURRENT_BINARY_DIR}/app_icons/${_name}.svg")
  configure_file("${file}" "${_copy}" COPYONLY)
  set_source_files_properties("${_copy}" PROPERTIES QT_RESOURCE_ALIAS "app_icons/${_name}.svg")
  list(APPEND _app_icons "${_copy}")
endforeach()

qt_add_qml_module(nightcap_ui STATIC
  URI Nightcap
  VERSION 1.0
  OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Nightcap"
  DEPENDENCIES QtQuick
  IMPORTS QtQuick QtQuick.Controls QtQuick.Layouts org.kde.kirigami
  SOURCES ${NIGHTCAP_UI_SOURCES}
  QML_FILES ${NIGHTCAP_UI_QML}
  RESOURCES ${NIGHTCAP_UI_ICONS} "${_logo}" "${_studio_logo}" ${_app_icons})
add_library(Nightcap::Ui ALIAS nightcap_ui)
# The Scene backgrounds are shaders, compiled here; without Qt ShaderTools that background has nothing to show.
find_package(Qt6 6.8 QUIET COMPONENTS ShaderTools)
if(TARGET Qt6::qsb)
  # One shader per launcher.background_scene choice, named after it; scenes/common.glsl is what they share.
  qt_add_shaders(nightcap_ui "nightcap_ui_scenes" PREFIX "/nightcap" FILES
    scenes/moonrise.frag scenes/abyss.frag scenes/hanami.frag scenes/suminagashi.frag scenes/rain.frag
    scenes/fireflies.frag scenes/aurora.frag)
  target_compile_definitions(nightcap_ui PRIVATE NIGHTCAP_UI_SCENES=1)
else()
  message(STATUS "Nightcap: no Qt ShaderTools; the launcher's Scene backgrounds are left out")
endif()
# The GPU is tried before the launcher's first window, since Qt ends the program when it can't start one there.
# Without the check the launcher stays on the CPU.
find_package(Qt6 6.8 QUIET COMPONENTS GuiPrivate)
if(TARGET Qt6::GuiPrivate)
  target_link_libraries(nightcap_ui PRIVATE Qt6::GuiPrivate)
  target_compile_definitions(nightcap_ui PRIVATE NIGHTCAP_UI_GPU_PROBE=1)
endif()
target_include_directories(nightcap_ui
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/app" "${CMAKE_CURRENT_SOURCE_DIR}/bridge")
target_link_libraries(nightcap_ui
  PUBLIC Qt6::Core Qt6::DBus Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Widgets ${_ui_links}
  PRIVATE Nightcap::CompileOptions)
target_compile_options(nightcap_uiplugin PRIVATE -w)
# Qt's QML compiler writes C++ that narrows; our warning set applies to our own sources.
get_target_property(_ui_generated nightcap_ui SOURCES)
list(FILTER _ui_generated INCLUDE REGEX "qmlcache")
set_source_files_properties(${_ui_generated} PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-float-conversion")
if(_ui_gpus)
  target_compile_definitions(nightcap_ui PRIVATE NIGHTCAP_UI_HAS_GPUS=1)
endif()
if(NIGHTCAP_UI_SETTINGS)
  find_package(Qt6 6.8 QUIET COMPONENTS WaylandClientPrivate)
  if(TARGET Qt6::WaylandClientPrivate)
    target_link_libraries(nightcap_ui PRIVATE Qt6::WaylandClientPrivate)
    set_source_files_properties(app/activation.cc app/window_menu.cc PROPERTIES
      COMPILE_DEFINITIONS NIGHTCAP_UI_WAYLAND_TOKEN=1 COMPILE_OPTIONS -w)
  else()
    message(STATUS "Nightcap: no Qt WaylandClient private headers; Settings passes its activation token through the environment and the launcher's own title bar shows its own window menu")
  endif()
  # ext-background-effect-v1, the compositor-neutral way to blur the desktop behind the launcher.
  find_package(Qt6 6.8 QUIET COMPONENTS WaylandScannerTools)
  if(TARGET Qt6::WaylandClientPrivate AND TARGET Qt6::qtwaylandscanner AND TARGET Wayland::Scanner)
    # wayland-scanner writes the protocol's interface tables as C.
    enable_language(C)
    qt6_generate_wayland_protocol_client_sources(nightcap_ui PRIVATE_CODE
      FILES "${CMAKE_CURRENT_SOURCE_DIR}/protocols/ext-background-effect-v1.xml")
    target_include_directories(nightcap_ui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(nightcap_ui PRIVATE NIGHTCAP_UI_HAS_BACKGROUND_EFFECT=1)
    get_target_property(_ui_wayland nightcap_ui SOURCES)
    list(FILTER _ui_wayland INCLUDE REGEX "ext-background-effect")
    set_source_files_properties(${_ui_wayland} bridge/desktop_blur.cc PROPERTIES COMPILE_OPTIONS -w)
  else()
    message(STATUS "Nightcap: no Qt Wayland scanner; the launcher's desktop blur asks only KWin")
  endif()
endif()

set(NIGHTCAP_KWINDOWSYSTEM AUTO CACHE STRING
  "KWindowSystem, for KWin's blur behind a see-through launcher: AUTO uses it when found, ON requires it, OFF skips it")
set_property(CACHE NIGHTCAP_KWINDOWSYSTEM PROPERTY STRINGS AUTO ON OFF)
# Only the launcher's window uses it, so a dialogs-only build never links it.
if(NIGHTCAP_UI_SETTINGS)
  if(NIGHTCAP_KWINDOWSYSTEM STREQUAL "ON")
    find_package(KF6WindowSystem REQUIRED)
  elseif(NIGHTCAP_KWINDOWSYSTEM STREQUAL "AUTO")
    find_package(KF6WindowSystem QUIET)
  endif()
  if(TARGET KF6::WindowSystem)
    target_link_libraries(nightcap_ui PRIVATE KF6::WindowSystem)
    target_compile_definitions(nightcap_ui PRIVATE NIGHTCAP_UI_HAS_KWINDOWSYSTEM=1)
  else()
    message(STATUS "Nightcap: no KWindowSystem; the launcher's desktop blur switch is hidden")
  endif()
endif()

add_executable(nightcap_launcher main.cc)
set_target_properties(nightcap_launcher PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools/run")
target_link_libraries(nightcap_launcher PRIVATE Nightcap::Ui nightcap_uiplugin Nightcap::CompileOptions)

set(NIGHTCAP_UI_QML_PATHS "${_qml_paths}" CACHE INTERNAL "QML files checked by qmllint")
set(NIGHTCAP_UI_QML_IMPORT_ROOT "${CMAKE_CURRENT_BINARY_DIR}" CACHE INTERNAL "Folder holding the Nightcap QML module")
