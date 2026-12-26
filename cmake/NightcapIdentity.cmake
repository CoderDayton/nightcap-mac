# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

# The app's ID, name and descriptions. The desktop entry, the AppStream
# metainfo and nightcap/identity.h are generated from these.
set(NIGHTCAP_APP_ID "io.github.CoderDayton.nightcap-mac")
set(NIGHTCAP_APP_NAME "Nightcap")
# Tells it apart from Nightcap 0.x, which is also named Nightcap.
set(NIGHTCAP_APP_GENERIC_NAME "Roblox Player (Mac client)")
set(NIGHTCAP_APP_COMMENT "Play Roblox on Linux through Roblox's macOS client")

set(NIGHTCAP_STUDIO_ID "${NIGHTCAP_APP_ID}-studio")
set(NIGHTCAP_STUDIO_NAME "Nightcap Studio")
set(NIGHTCAP_STUDIO_GENERIC_NAME "Roblox Studio (Mac client)")
set(NIGHTCAP_STUDIO_COMMENT "Run Roblox Studio on Linux through Roblox's macOS client")
# The name Vinegar gives .rbxl and .rbxlx files, so that both apps are offered for them.
set(NIGHTCAP_PLACE_TYPE "application/x-roblox-place")

set(NIGHTCAP_IDENTITY_DIR "${PROJECT_BINARY_DIR}/generated/identity")
configure_file(cmake/identity.h.in "${NIGHTCAP_IDENTITY_DIR}/nightcap/identity.h" @ONLY)
configure_file("packaging/desktop/${NIGHTCAP_APP_ID}.desktop.in" "${NIGHTCAP_IDENTITY_DIR}/${NIGHTCAP_APP_ID}.desktop"
               @ONLY)
configure_file("packaging/desktop/${NIGHTCAP_STUDIO_ID}.desktop.in"
               "${NIGHTCAP_IDENTITY_DIR}/${NIGHTCAP_STUDIO_ID}.desktop" @ONLY)
configure_file("packaging/desktop/${NIGHTCAP_STUDIO_ID}.xml.in" "${NIGHTCAP_IDENTITY_DIR}/${NIGHTCAP_STUDIO_ID}.xml"
               @ONLY)
configure_file("packaging/desktop/${NIGHTCAP_APP_ID}.metainfo.xml.in"
               "${NIGHTCAP_IDENTITY_DIR}/${NIGHTCAP_APP_ID}.metainfo.xml" @ONLY)
include_directories("${NIGHTCAP_IDENTITY_DIR}")
