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
set(_licenses "${CMAKE_INSTALL_DATADIR}/nightcap/licenses")
if(NIGHTCAP_LIBCXX_FOUND)
  install(FILES "${NIGHTCAP_LIBCXX_DYLIB}" DESTINATION "${_private}/darwin-root/usr/lib")
  # libc++abi and libunwind are linked into it.
  foreach(_runtime libcxx libcxxabi libunwind)
    install(FILES "${NIGHTCAP_LLVM_SOURCE_DIR}/${_runtime}/LICENSE.TXT" DESTINATION "${_licenses}" RENAME ${_runtime})
  endforeach()
endif()

install(FILES config/roblox_compatibility.json DESTINATION "${CMAKE_INSTALL_DATADIR}/nightcap/metadata")
# src/upscale/shaders.inc is compiled from these.
install(FILES third_party/sgsr2/LICENSE DESTINATION "${_licenses}" RENAME SGSR2)
install(FILES third_party/fsr3/LICENSE.txt DESTINATION "${_licenses}" RENAME FSR3)
# src/upscale/smaa.inc is compiled from third_party/smaa.
install(FILES third_party/smaa/LICENSE-SMAA-ACE.txt DESTINATION "${_licenses}" RENAME SMAA)
# Header-only libraries compiled into the programs.
install(FILES third_party/licenses/VulkanMemoryAllocator.txt DESTINATION "${_licenses}" RENAME VulkanMemoryAllocator)
install(FILES third_party/licenses/nlohmann-json.txt DESTINATION "${_licenses}" RENAME nlohmann-json)
install(FILES "${NIGHTCAP_IDENTITY_DIR}/${_app_id}.desktop" "${NIGHTCAP_IDENTITY_DIR}/${NIGHTCAP_STUDIO_ID}.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES "${NIGHTCAP_IDENTITY_DIR}/${NIGHTCAP_STUDIO_ID}.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/mime/packages")
install(FILES "${NIGHTCAP_IDENTITY_DIR}/${_app_id}.metainfo.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
install(FILES "packaging/${_app_id}.svg" "packaging/${NIGHTCAP_STUDIO_ID}.svg" DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(DIRECTORY packaging/icons/hicolor DESTINATION "${CMAKE_INSTALL_DATADIR}/icons")
