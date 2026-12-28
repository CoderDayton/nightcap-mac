# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

set(CPACK_PACKAGE_NAME nightcap-mac)
set(CPACK_PACKAGE_VENDOR CoderDayton)
set(CPACK_PACKAGE_CONTACT "CoderDayton <coderdayton14@gmail.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Runs Roblox's macOS client on Linux")
set(CPACK_PACKAGE_DESCRIPTION
  "Nightcap's Mac edition runs Roblox's macOS desktop client on Linux through its own Darwin layer and draws its Metal graphics with Vulkan.")
set(CPACK_PACKAGE_HOMEPAGE_URL https://github.com/CoderDayton/nightcap-mac)
set(CPACK_PACKAGING_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_RELEASE 1)
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE amd64)
set(CPACK_DEBIAN_PACKAGE_SECTION games)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS
  "hicolor-icon-theme, qml6-module-org-kde-kirigami, qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-dialogs, qml6-module-qtquick-layouts, qml6-module-qtquick-templates, qml6-module-qtquick-window, qml6-module-qtqml-workerscript, qt6-svg-plugins")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "mesa-vulkan-drivers | vulkan-icd, gamemode")
set(CPACK_DEBIAN_PACKAGE_SUGGESTS libopenxr-loader1)

set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_RELEASE 1)
set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
set(CPACK_RPM_PACKAGE_ARCHITECTURE x86_64)
set(CPACK_RPM_PACKAGE_LICENSE GPL-3.0-or-later)
set(CPACK_RPM_PACKAGE_GROUP Amusements/Games)
set(CPACK_RPM_PACKAGE_URL "${CPACK_PACKAGE_HOMEPAGE_URL}")
set(CPACK_RPM_PACKAGE_REQUIRES "hicolor-icon-theme, kf6-kirigami, qt6-qtdeclarative, qt6-qtsvg")
set(CPACK_RPM_PACKAGE_SUGGESTS "gamemode, openxr-libs")

# The shader translator loads LLVM at run time, so neither generator finds it among the linked libraries.
if(NIGHTCAP_LLVM_SONAME MATCHES "^libLLVM\\.so\\.([0-9]+)")
  string(APPEND CPACK_DEBIAN_PACKAGE_DEPENDS ", libllvm${CMAKE_MATCH_1}")
  string(APPEND CPACK_RPM_PACKAGE_REQUIRES ", ${NIGHTCAP_LLVM_SONAME}()(64bit)")
endif()

set(_extra "${PROJECT_BINARY_DIR}/cpack-extra")
set(_share "${CPACK_PACKAGING_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}")
configure_file(LICENSE "${_extra}/deb${_share}/doc/nightcap-mac/copyright" COPYONLY)
configure_file(LICENSE "${_extra}/rpm${_share}/licenses/nightcap-mac/LICENSE" COPYONLY)
configure_file(cmake/NightcapPackageGenerator.cmake.in "${_extra}/generator.cmake" @ONLY)
set(CPACK_PROJECT_CONFIG_FILE "${_extra}/generator.cmake")

set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
  "${_share}/applications" "${_share}/metainfo" "${_share}/mime" "${_share}/mime/packages" "${_share}/licenses" "${_share}/icons" "${_share}/icons/hicolor"
  "${_share}/icons/hicolor/scalable" "${_share}/icons/hicolor/scalable/apps")
file(GLOB _icon_sizes RELATIVE "${PROJECT_SOURCE_DIR}/packaging/icons/hicolor"
  "${PROJECT_SOURCE_DIR}/packaging/icons/hicolor/*")
foreach(size IN LISTS _icon_sizes)
  list(APPEND CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    "${_share}/icons/hicolor/${size}" "${_share}/icons/hicolor/${size}/apps")
endforeach()

include(CPack)
