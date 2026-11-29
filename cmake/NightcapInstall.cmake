# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

include(GNUInstallDirs)

set(_private "${CMAKE_INSTALL_LIBDIR}/nightcap")
set(_app_id "${NIGHTCAP_APP_ID}")

install(TARGETS nightcap nightcap-updater RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
foreach(helper nightcap_launcher nightcap_webview_helper)
  if(TARGET ${helper})
    install(TARGETS ${helper} RUNTIME DESTINATION "${_private}")
  endif()
endforeach()
if(NIGHTCAP_LIBCXX_FOUND)
  install(FILES "${NIGHTCAP_LIBCXX_DYLIB}" DESTINATION "${_private}/darwin-root/usr/lib")
endif()

install(FILES config/roblox_compatibility.json DESTINATION "${CMAKE_INSTALL_DATADIR}/nightcap/metadata")
# src/upscale/shaders.inc is compiled from these.
install(FILES third_party/sgsr2/LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/nightcap/licenses" RENAME SGSR2)
install(FILES third_party/fsr3/LICENSE.txt DESTINATION "${CMAKE_INSTALL_DATADIR}/nightcap/licenses" RENAME FSR3)
install(FILES "${NIGHTCAP_IDENTITY_DIR}/${_app_id}.desktop" DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES "${NIGHTCAP_IDENTITY_DIR}/${_app_id}.metainfo.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
install(FILES "packaging/${_app_id}.svg" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(DIRECTORY packaging/icons/hicolor DESTINATION "${CMAKE_INSTALL_DATADIR}/icons")
