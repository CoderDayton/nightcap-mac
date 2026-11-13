# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

add_executable(nightcap-run main.cc client_patches.cc)
target_link_libraries(nightcap-run PRIVATE
  Nightcap::Darwin
  Nightcap::Loader
  Nightcap::Config
  Nightcap::RuntimeSupport
  Nightcap::GameSession
  Nightcap::CompileOptions)
# With the updater built, nightcap-run alone runs the installed client.
if(TARGET Nightcap::UpdatePreflight AND TARGET Nightcap::Update)
  target_link_libraries(nightcap-run PRIVATE Nightcap::UpdatePreflight)
  target_compile_definitions(nightcap-run PRIVATE
    NIGHTCAP_HAS_UPDATER
    NIGHTCAP_DEFAULT_SYSTEM_ROOT="${CMAKE_BINARY_DIR}/darwin-root")
endif()
if(TARGET Nightcap::TextureOverride AND TARGET Nightcap::Metal)
  target_link_libraries(nightcap-run PRIVATE Nightcap::TextureOverride)
  target_compile_definitions(nightcap-run PRIVATE NIGHTCAP_HAS_TEXTURE_OVERRIDES)
endif()
if(TARGET Nightcap::RuntimeGio)
  target_link_libraries(nightcap-run PRIVATE Nightcap::RuntimeGio)
  target_compile_definitions(nightcap-run PRIVATE NIGHTCAP_HAS_RUNTIME_GIO)
endif()
if(TARGET Nightcap::SkyPack)
  target_link_libraries(nightcap-run PRIVATE Nightcap::SkyPack)
  target_compile_definitions(nightcap-run PRIVATE NIGHTCAP_HAS_SKY_PACK)
endif()
