# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

include(GNUInstallDirs)

set(_private "${CMAKE_INSTALL_LIBDIR}/nightcap")
set(_app_id io.github.CoderDayton.nightcap-next)

install(TARGETS nightcap nightcap-updater RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
foreach(helper nightcap_settings nightcap_failure_dialog nightcap_webview_helper nightcap_cookie_helper)
  if(TARGET ${helper})
    install(TARGETS ${helper} RUNTIME DESTINATION "${_private}")
  endif()
endforeach()
if(NIGHTCAP_LIBCXX_FOUND)
  install(FILES "${NIGHTCAP_LIBCXX_DYLIB}" DESTINATION "${_private}/darwin-root/usr/lib")
endif()

install(FILES config/roblox_compatibility.json DESTINATION "${CMAKE_INSTALL_DATADIR}/nightcap/metadata")
install(FILES "packaging/${_app_id}.desktop" DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES "packaging/${_app_id}.metainfo.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
install(FILES "packaging/${_app_id}.svg" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(DIRECTORY packaging/icons/hicolor DESTINATION "${CMAKE_INSTALL_DATADIR}/icons")
