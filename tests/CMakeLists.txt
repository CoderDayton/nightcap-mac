# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(GTest REQUIRED)
include(GoogleTest)
include_directories("${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(macho_test
  macho/image_test.cc
  macho/fixups_test.cc
  macho/exports_test.cc
  macho/malformed_test.cc)
target_link_libraries(macho_test PRIVATE
  Nightcap::MachO
  Nightcap::CompileOptions
  GTest::gtest_main)
target_include_directories(macho_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(loader_test
  loader/path_resolution_test.cc
  loader/linker_test.cc)
target_link_libraries(loader_test PRIVATE
  Nightcap::Loader
  Nightcap::CompileOptions
  GTest::gtest_main)
# Unit tests reach internal headers such as loader/path_resolution.h.
target_include_directories(loader_test PRIVATE "${PROJECT_SOURCE_DIR}/src")

add_executable(darwin_test
  darwin/cxx_test.cc
  darwin/zlib_test.cc
  darwin/libxml2_test.cc
  darwin/system_libs_test.cc
  darwin/dispatch_test.cc
  darwin/core_pinning_test.cc
  darwin/appkit_test.cc
  darwin/anti_afk_test.cc
  darwin/carbon_test.cc
  darwin/coregraphics_test.cc
  darwin/coretext_test.cc
  darwin/iokit_test.cc
  darwin/devices_test.cc
  darwin/security_test.cc
  darwin/coreaudio_test.cc
  darwin/video_test.cc
  darwin/webkit_test.cc
  darwin/dates_test.cc
  darwin/url_request_test.cc
  darwin/gamecontroller_test.cc
  darwin/metal_test.cc
  darwin/opengl_test.cc
  darwin/coreservices_test.cc
  darwin/bundle_test.cc
  darwin/url_test.cc
  darwin/string_test.cc
  darwin/locale_test.cc
  darwin/foundation_test.cc
  darwin/dl_test.cc
  darwin/event_test.cc
  darwin/file_test.cc
  darwin/file_overlay_test.cc
  darwin/ipc_exception_test.cc
  darwin/ipc_kqueue_test.cc
  darwin/ipc_notify_test.cc
  darwin/ipc_test.cc
  darwin/ipc_wire_test.cc
  darwin/libsystem_test.cc
  darwin/local_proxy_test.cc
  darwin/mach_test.cc
  darwin/malloc_test.cc
  darwin/misc_test.cc
  darwin/objc_arc_test.cc
  darwin/objc_exception_test.cc
  darwin/objc_forward_test.cc
  darwin/objc_test.cc
  darwin/pthread_test.cc
  darwin/spawn_test.cc
  darwin/system_test.cc
  darwin/systemconfiguration_test.cc)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
target_link_libraries(darwin_test PRIVATE
  Nightcap::Darwin
  OpenSSL::Crypto
  Nightcap::CompileOptions
  GTest::gtest_main)
target_include_directories(darwin_test PRIVATE "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/src/darwin")
if(NIGHTCAP_DARWIN_HAS_CAIRO)
  target_compile_definitions(darwin_test PRIVATE NIGHTCAP_TEST_CG_DRAWS=1)
endif()
if(TARGET Nightcap::WebViewHost)
  target_sources(darwin_test PRIVATE darwin/web_panel_test.cc)
  target_include_directories(darwin_test PRIVATE "${PROJECT_SOURCE_DIR}/src/webview" "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
if(TARGET Nightcap::Window)
  target_sources(darwin_test PRIVATE darwin/sdl_backend_test.cc)
  target_link_libraries(darwin_test PRIVATE SDL3::SDL3)
endif()
# The Metal test assembles its shaders with LLVM.
if(TARGET Nightcap::Metal)
  target_compile_definitions(darwin_test PRIVATE NIGHTCAP_TEST_ASSEMBLES_SHADERS=1)
  if(TARGET Nightcap::TextureOverride)
    target_compile_definitions(darwin_test PRIVATE NIGHTCAP_TEST_TEXTURE_OVERRIDES=1 NIGHTCAP_HAVE_METAL=1)
    target_include_directories(darwin_test PRIVATE "${PROJECT_SOURCE_DIR}/src/graphics/texture_override")
    target_link_libraries(darwin_test PRIVATE Nightcap::TextureOverride Nightcap::Metal)
  endif()
  target_include_directories(darwin_test SYSTEM PRIVATE "${NIGHTCAP_LLVM_INCLUDE_DIR}")
  target_link_libraries(darwin_test PRIVATE Nightcap::Air "${NIGHTCAP_LLVM_LIBRARY}")
endif()

if(NIGHTCAP_MACHO_FIXTURES_FOUND)
  set(fixture_dir "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
  nightcap_macho_fixture(macho_fixture_dylib
    DYLIB INSTALL_NAME @rpath/libfixture.dylib
    SOURCES macho/fixtures/libfixture.c
    OUTPUT "${fixture_dir}/libfixture.dylib")
  nightcap_macho_fixture(macho_fixture_executable
    SOURCES macho/fixtures/main.c
    LINK "${fixture_dir}/libfixture.dylib"
    LDFLAGS -rpath @executable_path -rpath @loader_path/../lib
    OUTPUT "${fixture_dir}/fixture")
  add_dependencies(macho_fixture_executable macho_fixture_dylib)
  # The same program depending on an absolute install name, for system-root tests.
  nightcap_macho_fixture(macho_fixture_absolute_dylib
    DYLIB INSTALL_NAME /usr/lib/libfixture_absolute.dylib
    SOURCES macho/fixtures/libfixture.c
    OUTPUT "${fixture_dir}/libfixture_absolute.dylib")
  nightcap_macho_fixture(macho_fixture_absolute_executable
    SOURCES macho/fixtures/main.c
    LINK "${fixture_dir}/libfixture_absolute.dylib"
    OUTPUT "${fixture_dir}/fixture_absolute")
  add_dependencies(macho_fixture_absolute_executable macho_fixture_absolute_dylib)
  # Libraries loaded while the program runs. plugins/ is on no search path but the plugin's own.
  nightcap_macho_fixture(macho_fixture_plugin_dep
    DYLIB INSTALL_NAME @rpath/libplugin_dep.dylib
    SOURCES macho/fixtures/plugin_dep.c
    OUTPUT "${fixture_dir}/plugins/libplugin_dep.dylib")
  nightcap_macho_fixture(macho_fixture_plugin
    DYLIB INSTALL_NAME @rpath/libplugin.dylib
    SOURCES macho/fixtures/plugin.c
    LINK "${fixture_dir}/libfixture.dylib" "${fixture_dir}/plugins/libplugin_dep.dylib"
    LDFLAGS -rpath @loader_path
    OUTPUT "${fixture_dir}/plugins/libplugin.dylib")
  add_dependencies(macho_fixture_plugin macho_fixture_dylib macho_fixture_plugin_dep)
  nightcap_macho_fixture(macho_fixture_plugin_unbound
    DYLIB INSTALL_NAME @rpath/libplugin_unbound.dylib
    SOURCES macho/fixtures/plugin_unbound.c
    LDFLAGS -undefined dynamic_lookup
    OUTPUT "${fixture_dir}/plugins/libplugin_unbound.dylib")
  nightcap_macho_fixture(macho_fixture_gone
    DYLIB INSTALL_NAME @rpath/libgone.dylib
    SOURCES macho/fixtures/plugin_dep.c
    OUTPUT "${fixture_dir}/gone/libgone.dylib")
  nightcap_macho_fixture(macho_fixture_plugin_broken
    DYLIB INSTALL_NAME @rpath/libplugin_broken.dylib
    SOURCES macho/fixtures/plugin_broken.c
    LINK "${fixture_dir}/gone/libgone.dylib"
    OUTPUT "${fixture_dir}/plugins/libplugin_broken.dylib")
  add_dependencies(macho_fixture_plugin_broken macho_fixture_gone)
  add_dependencies(macho_test macho_fixture_executable)
  add_dependencies(loader_test macho_fixture_executable macho_fixture_absolute_executable macho_fixture_plugin
    macho_fixture_plugin_unbound macho_fixture_plugin_broken)
  # Linking against the generated stub makes libSystem binds two-level, as in the client.
  set(libsystem_tbd "${fixture_dir}/libSystem.tbd")
  add_custom_command(
    OUTPUT "${libsystem_tbd}"
    COMMAND nightcap-darwin-tbd > "${libsystem_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating libSystem.tbd")
  nightcap_macho_fixture(darwin_fixture_libsystem_probe
    SOURCES darwin/fixtures/libsystem_probe.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/libsystem_probe")
  nightcap_macho_fixture(darwin_fixture_pthread_probe
    SOURCES darwin/fixtures/pthread_probe.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/pthread_probe")
  nightcap_macho_fixture(darwin_fixture_file_probe
    SOURCES darwin/fixtures/file_probe.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/file_probe")
  nightcap_macho_fixture(darwin_fixture_system_probe
    SOURCES darwin/fixtures/system_probe.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/system_probe")
  nightcap_macho_fixture(darwin_fixture_mach_probe
    SOURCES darwin/fixtures/mach_probe.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/mach_probe")
  foreach(probe dispatch malloc misc ipc spawn event dl)
    nightcap_macho_fixture(darwin_fixture_${probe}_probe
      SOURCES darwin/fixtures/${probe}_probe.c
      LINK "${libsystem_tbd}"
      OUTPUT "${fixture_dir}/${probe}_probe")
    add_dependencies(darwin_test darwin_fixture_${probe}_probe)
  endforeach()
  add_dependencies(darwin_test
    darwin_fixture_libsystem_probe darwin_fixture_pthread_probe darwin_fixture_file_probe
    darwin_fixture_system_probe darwin_fixture_mach_probe)
  set(libobjc_tbd "${fixture_dir}/libobjc.tbd")
  add_custom_command(
    OUTPUT "${libobjc_tbd}"
    COMMAND nightcap-darwin-tbd libobjc > "${libobjc_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating libobjc.tbd")
  nightcap_macho_fixture(darwin_fixture_objc_probe OBJC
    SOURCES darwin/fixtures/objc_probe.m
    LINK "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/objc_probe")
  add_dependencies(darwin_test darwin_fixture_objc_probe)
  nightcap_macho_fixture(darwin_fixture_plugin_objc OBJC
    DYLIB INSTALL_NAME @rpath/libplugin_objc.dylib
    SOURCES darwin/fixtures/plugin_objc.m
    LINK "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/plugins/libplugin_objc.dylib")
  add_dependencies(darwin_test darwin_fixture_plugin_objc macho_fixture_plugin_dep)
  nightcap_macho_fixture(darwin_fixture_plugin_local
    DYLIB INSTALL_NAME @rpath/libplugin_local.dylib
    SOURCES darwin/fixtures/plugin_local.c
    OUTPUT "${fixture_dir}/plugins/libplugin_local.dylib")
  nightcap_macho_fixture(darwin_fixture_plugin_badinit
    DYLIB INSTALL_NAME @rpath/libplugin_badinit.dylib
    SOURCES darwin/fixtures/plugin_badinit.c
    OUTPUT "${fixture_dir}/plugins/libplugin_badinit.dylib")
  add_dependencies(darwin_test darwin_fixture_plugin_local darwin_fixture_plugin_badinit)
  set(libz_tbd "${fixture_dir}/libz.tbd")
  file(WRITE "${libz_tbd}"
    "--- !tapi-tbd\ntbd-version: 4\ntargets: [ x86_64-macos ]\ninstall-name: '/usr/lib/libz.1.dylib'\n"
    "current-version: 1.2.12\nexports:\n  - targets: [ x86_64-macos ]\n    symbols: [ _compress2, _crc32, _deflate, _deflateEnd, _deflateInit2_, _inflate,\n"
    "               _inflateEnd, _inflateInit2_, _uncompress ]\n...\n")
  nightcap_macho_fixture(darwin_fixture_zlib_probe
    SOURCES darwin/fixtures/zlib_probe.c
    LINK "${libz_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/zlib_probe")
  add_dependencies(darwin_test darwin_fixture_zlib_probe)
  set(hostbase_tbd "${fixture_dir}/libhostbase.tbd")
  file(WRITE "${hostbase_tbd}"
    "--- !tapi-tbd\ntbd-version: 4\ntargets: [ x86_64-macos ]\ninstall-name: '/usr/lib/libhostbase.dylib'\n"
    "current-version: 1\nexports:\n  - targets: [ x86_64-macos ]\n    objc-classes: [ HostBase ]\n...\n")
  nightcap_macho_fixture(darwin_fixture_objc_slide_probe OBJC
    SOURCES darwin/fixtures/objc_slide_probe.m
    LINK "${hostbase_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/objc_slide_probe")
  add_dependencies(darwin_test darwin_fixture_objc_slide_probe)
  nightcap_macho_fixture(darwin_fixture_objc_arc_probe OBJC ARC
    SOURCES darwin/fixtures/objc_arc_probe.m
    LINK "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/objc_arc_probe")
  add_dependencies(darwin_test darwin_fixture_objc_arc_probe)
  nightcap_macho_fixture(darwin_fixture_objc_forward_probe OBJC
    SOURCES darwin/fixtures/objc_forward_probe.m
    LINK "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/objc_forward_probe")
  add_dependencies(darwin_test darwin_fixture_objc_forward_probe)
  set(foundation_tbd "${fixture_dir}/Foundation.tbd")
  add_custom_command(
    OUTPUT "${foundation_tbd}"
    COMMAND nightcap-darwin-tbd foundation > "${foundation_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating Foundation.tbd")
  set(corefoundation_tbd "${fixture_dir}/CoreFoundation.tbd")
  add_custom_command(
    OUTPUT "${corefoundation_tbd}"
    COMMAND nightcap-darwin-tbd corefoundation > "${corefoundation_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating CoreFoundation.tbd")
  set(usernotifications_tbd "${fixture_dir}/UserNotifications.tbd")
  add_custom_command(
    OUTPUT "${usernotifications_tbd}"
    COMMAND nightcap-darwin-tbd usernotifications > "${usernotifications_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating UserNotifications.tbd")
  nightcap_macho_fixture(darwin_fixture_foundation_probe OBJC
    SOURCES darwin/fixtures/foundation_probe.m
    LINK "${foundation_tbd}" "${corefoundation_tbd}" "${usernotifications_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/foundation_probe")
  add_dependencies(darwin_test darwin_fixture_foundation_probe)
  set(appkit_tbd "${fixture_dir}/AppKit.tbd")
  add_custom_command(
    OUTPUT "${appkit_tbd}"
    COMMAND nightcap-darwin-tbd appkit > "${appkit_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating AppKit.tbd")
  set(quartzcore_tbd "${fixture_dir}/QuartzCore.tbd")
  add_custom_command(
    OUTPUT "${quartzcore_tbd}"
    COMMAND nightcap-darwin-tbd quartzcore > "${quartzcore_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating QuartzCore.tbd")
  set(coregraphics_tbd "${fixture_dir}/CoreGraphics.tbd")
  add_custom_command(
    OUTPUT "${coregraphics_tbd}"
    COMMAND nightcap-darwin-tbd coregraphics > "${coregraphics_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating CoreGraphics.tbd")
  nightcap_macho_fixture(darwin_fixture_appkit_probe OBJC
    SOURCES darwin/fixtures/appkit_probe.m
    LINK "${appkit_tbd}" "${coregraphics_tbd}" "${quartzcore_tbd}" "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/appkit_probe")
  add_dependencies(darwin_test darwin_fixture_appkit_probe)
  set(carbon_tbd "${fixture_dir}/Carbon.tbd")
  add_custom_command(
    OUTPUT "${carbon_tbd}"
    COMMAND nightcap-darwin-tbd carbon > "${carbon_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating Carbon.tbd")
  nightcap_macho_fixture(darwin_fixture_carbon_probe OBJC
    SOURCES darwin/fixtures/carbon_probe.m
    LINK "${carbon_tbd}" "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/carbon_probe")
  add_dependencies(darwin_test darwin_fixture_carbon_probe)
  set(coreservices_tbd "${fixture_dir}/CoreServices.tbd")
  add_custom_command(
    OUTPUT "${coreservices_tbd}"
    COMMAND nightcap-darwin-tbd coreservices > "${coreservices_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating CoreServices.tbd")
  nightcap_macho_fixture(darwin_fixture_coreservices_probe OBJC
    SOURCES darwin/fixtures/coreservices_probe.m
    LINK "${coreservices_tbd}" "${carbon_tbd}" "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/coreservices_probe")
  add_dependencies(darwin_test darwin_fixture_coreservices_probe)
  nightcap_macho_fixture(darwin_fixture_bundle_probe
    SOURCES darwin/fixtures/bundle_probe.c
    LINK "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/bundle_probe")
  add_dependencies(darwin_test darwin_fixture_bundle_probe)
  nightcap_macho_fixture(darwin_fixture_url_probe
    SOURCES darwin/fixtures/url_probe.c
    LINK "${corefoundation_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/url_probe")
  add_dependencies(darwin_test darwin_fixture_url_probe)
  nightcap_macho_fixture(darwin_fixture_string_probe
    SOURCES darwin/fixtures/string_probe.c
    LINK "${corefoundation_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/string_probe")
  add_dependencies(darwin_test darwin_fixture_string_probe)
  nightcap_macho_fixture(darwin_fixture_locale_probe
    SOURCES darwin/fixtures/locale_probe.c
    LINK "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/locale_probe")
  add_dependencies(darwin_test darwin_fixture_locale_probe)
  nightcap_macho_fixture(darwin_fixture_coregraphics_probe OBJC
    SOURCES darwin/fixtures/coregraphics_probe.m
    LINK "${coregraphics_tbd}" "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/coregraphics_probe")
  add_dependencies(darwin_test darwin_fixture_coregraphics_probe)
  set(security_tbd "${fixture_dir}/Security.tbd")
  set(coretext_tbd "${fixture_dir}/CoreText.tbd")
  foreach(framework security coretext)
    add_custom_command(
      OUTPUT "${${framework}_tbd}"
      COMMAND nightcap-darwin-tbd ${framework} > "${${framework}_tbd}"
      DEPENDS nightcap-darwin-tbd
      COMMENT "Generating ${framework}.tbd")
  endforeach()
  nightcap_macho_fixture(darwin_fixture_security_probe
    SOURCES darwin/fixtures/security_probe.c
    LINK "${security_tbd}" "${coretext_tbd}" "${corefoundation_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/security_probe")
  add_dependencies(darwin_test darwin_fixture_security_probe)
  nightcap_macho_fixture(darwin_fixture_coretext_probe
    SOURCES darwin/fixtures/coretext_probe.c
    LINK "${coretext_tbd}" "${coregraphics_tbd}" "${appkit_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/coretext_probe")
  add_dependencies(darwin_test darwin_fixture_coretext_probe)
  set(coreaudio_tbd "${fixture_dir}/CoreAudio.tbd")
  set(audiotoolbox_tbd "${fixture_dir}/AudioToolbox.tbd")
  foreach(framework coreaudio audiotoolbox)
    add_custom_command(
      OUTPUT "${${framework}_tbd}"
      COMMAND nightcap-darwin-tbd ${framework} > "${${framework}_tbd}"
      DEPENDS nightcap-darwin-tbd
      COMMENT "Generating ${framework}.tbd")
  endforeach()
  nightcap_macho_fixture(darwin_fixture_coreaudio_probe
    SOURCES darwin/fixtures/coreaudio_probe.c
    LINK "${coreaudio_tbd}" "${audiotoolbox_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/coreaudio_probe")
  add_dependencies(darwin_test darwin_fixture_coreaudio_probe)
  set(video_tbds)
  foreach(framework corevideo coremedia videotoolbox iosurface)
    add_custom_command(
      OUTPUT "${fixture_dir}/${framework}.tbd"
      COMMAND nightcap-darwin-tbd ${framework} > "${fixture_dir}/${framework}.tbd"
      DEPENDS nightcap-darwin-tbd
      COMMENT "Generating ${framework}.tbd")
    list(APPEND video_tbds "${fixture_dir}/${framework}.tbd")
  endforeach()
  nightcap_macho_fixture(darwin_fixture_video_probe
    SOURCES darwin/fixtures/video_probe.c
    LINK ${video_tbds} "${corefoundation_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/video_probe")
  add_dependencies(darwin_test darwin_fixture_video_probe)
  set(iokit_tbd "${fixture_dir}/IOKit.tbd")
  add_custom_command(
    OUTPUT "${iokit_tbd}"
    COMMAND nightcap-darwin-tbd iokit > "${iokit_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating IOKit.tbd")
  nightcap_macho_fixture(darwin_fixture_iokit_probe OBJC
    SOURCES darwin/fixtures/iokit_probe.m
    LINK "${iokit_tbd}" "${corefoundation_tbd}" "${foundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/iokit_probe")
  add_dependencies(darwin_test darwin_fixture_iokit_probe)
  set(gamecontroller_tbd "${fixture_dir}/GameController.tbd")
  add_custom_command(
    OUTPUT "${gamecontroller_tbd}"
    COMMAND nightcap-darwin-tbd gamecontroller > "${gamecontroller_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating GameController.tbd")
  set(corehaptics_tbd "${fixture_dir}/CoreHaptics.tbd")
  add_custom_command(
    OUTPUT "${corehaptics_tbd}"
    COMMAND nightcap-darwin-tbd corehaptics > "${corehaptics_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating CoreHaptics.tbd")
  nightcap_macho_fixture(darwin_fixture_gamecontroller_probe OBJC
    SOURCES darwin/fixtures/gamecontroller_probe.m
    LINK "${gamecontroller_tbd}" "${corehaptics_tbd}" "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/gamecontroller_probe")
  add_dependencies(darwin_test darwin_fixture_gamecontroller_probe)
  set(metal_tbd "${fixture_dir}/Metal.tbd")
  add_custom_command(
    OUTPUT "${metal_tbd}"
    COMMAND nightcap-darwin-tbd metal > "${metal_tbd}"
    DEPENDS nightcap-darwin-tbd
    COMMENT "Generating Metal.tbd")
  nightcap_macho_fixture(darwin_fixture_metal_probe OBJC
    SOURCES darwin/fixtures/metal_probe.m
    LINK "${metal_tbd}" "${appkit_tbd}" "${quartzcore_tbd}" "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/metal_probe")
  add_dependencies(darwin_test darwin_fixture_metal_probe)
  nightcap_macho_fixture(darwin_fixture_hello OBJC
    SOURCES darwin/fixtures/hello.m
    LINK "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/hello")
  add_test(NAME nightcap_run_hello COMMAND nightcap "${fixture_dir}/hello")
  set_tests_properties(nightcap_run_hello PROPERTIES
    PASS_REGULAR_EXPRESSION "\\[nightcap\\] version=.*hello from Mach-O, argc=1.*hello from Foundation, 42" WILL_FAIL FALSE
    # Only one Nightcap runs at a time.
    RESOURCE_LOCK nightcap_instance
    # Keeps the run off the user's real config and logs.
    ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_hello;NIGHTCAP_CONFIG_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_hello/config;NIGHTCAP_STATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_hello/state;NIGHTCAP_CACHE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_hello/cache")
  add_test(NAME nightcap_temporary_directory_is_in_its_cache COMMAND nightcap "${fixture_dir}/hello")
  set_tests_properties(nightcap_temporary_directory_is_in_its_cache PROPERTIES
    PASS_REGULAR_EXPRESSION "TMPDIR=[^\n]*/run_tmp/cache/player/\\.\nNSTemporaryDirectory=[^\n]*/run_tmp/cache/player/\\.\n"
    RESOURCE_LOCK nightcap_instance
    ENVIRONMENT "TMPDIR=/tmp;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_tmp;NIGHTCAP_CONFIG_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_tmp/config;NIGHTCAP_STATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_tmp/state;NIGHTCAP_CACHE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_tmp/cache")
  # Studio is known by its program's name.
  set(studio_fixture "${CMAKE_CURRENT_BINARY_DIR}/run_studio_tmp/RobloxStudio")
  add_test(NAME nightcap_studio_temporary_directory_is_its_own COMMAND sh -c
    "mkdir -p '${CMAKE_CURRENT_BINARY_DIR}/run_studio_tmp' && cp '${fixture_dir}/hello' '${studio_fixture}' && exec '$<TARGET_FILE:nightcap>' --headless '${studio_fixture}'")
  set_tests_properties(nightcap_studio_temporary_directory_is_its_own PROPERTIES
    PASS_REGULAR_EXPRESSION "TMPDIR=[^\n]*/run_studio_tmp/cache/studio/\\.\nNSTemporaryDirectory=[^\n]*/run_studio_tmp/cache/studio/\\.\n"
    ENVIRONMENT "TMPDIR=/tmp;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_studio_tmp;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_studio_tmp/data;NIGHTCAP_CONFIG_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_studio_tmp/config;NIGHTCAP_STATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_studio_tmp/state;NIGHTCAP_CACHE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_studio_tmp/cache")
  nightcap_macho_fixture(darwin_fixture_studio_restart OBJC
    SOURCES darwin/fixtures/studio_restart.m
    LINK "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/studio_restart")
  set(restart_run "${CMAKE_CURRENT_BINARY_DIR}/run_studio_restart")
  add_test(NAME nightcap_studio_copies_share_the_sign_in COMMAND sh -c
    "rm -rf -- '${restart_run}' && mkdir -p '${restart_run}' && cp '${fixture_dir}/studio_restart' '${restart_run}/RobloxStudio' && exec '$<TARGET_FILE:nightcap>' --headless '${restart_run}/RobloxStudio'")
  set_tests_properties(nightcap_studio_copies_share_the_sign_in PROPERTIES
    PASS_REGULAR_EXPRESSION "first: sign-in=fake copy=missing later=missing\\..*second: sign-in=fake copy=1 later=1\\."
    ENVIRONMENT "NIGHTCAP_KEYRING=0;HOME=${restart_run};XDG_CONFIG_HOME=${restart_run}/config;XDG_STATE_HOME=${restart_run}/state;XDG_DATA_HOME=${restart_run}/data;XDG_CACHE_HOME=${restart_run}/cache;NIGHTCAP_CONFIG_ROOT=${restart_run}/config/nightcap;NIGHTCAP_STATE_ROOT=${restart_run}/state/nightcap;NIGHTCAP_CACHE_ROOT=${restart_run}/cache/nightcap")
  add_dependencies(darwin_test darwin_fixture_studio_restart)
  nightcap_macho_fixture(darwin_fixture_studio_copy_outlives
    SOURCES darwin/fixtures/studio_copy_outlives.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/studio_copy_outlives")
  # One per way a Studio window's process can end. 1102 is BOOTSTRAP_UNKNOWN_SERVICE: the first one's names go.
  foreach(close return exit _exit kill)
    set(copy_run "${CMAKE_CURRENT_BINARY_DIR}/run_studio_copy_${close}")
    set(copy_program "${copy_run}/RobloxStudio.app/Contents/MacOS/RobloxStudio")
    set(copy_test nightcap_studio_copies_outlive_the_first_${close})
    # The first one's process is gone before the copy goes on; the take-over may come on either side of that.
    set(copy_took "(takes its place.*first: cleaned up\\.|first: cleaned up\\..*takes its place)")
    if(close STREQUAL "_exit" OR close STREQUAL "kill")
      set(copy_took "takes its place")
    endif()
    add_test(NAME ${copy_test} COMMAND sh -c
      "rm -rf -- '${copy_run}' && mkdir -p '${copy_run}/RobloxStudio.app/Contents/MacOS' && cp '${fixture_dir}/studio_copy_outlives' '${copy_program}' && { { '$<TARGET_FILE:nightcap>' --headless '${copy_program}'; true; } | cat; sleep 2; for p in $(pgrep -f '[-]-studio-hub'); do grep -qzx 'XDG_STATE_HOME=${copy_run}/state' /proc/$p/environ 2>/dev/null && echo 'messaging left running'; done; true; }")
    set_tests_properties(${copy_test} PROPERTIES
      PASS_REGULAR_EXPRESSION "first: menus=1\\..*second: menus=1\\..*${copy_took}.*second: still open\\..*second: finds first=1102\\..*second: checks in=0\\..*third: menus=1\\..*third: finds second=0\\."
      FAIL_REGULAR_EXPRESSION "messaging left running"
      TIMEOUT 60
      ENVIRONMENT "COPY_FIRST_CLOSES=${close};NIGHTCAP_KEYRING=0;HOME=${copy_run};XDG_CONFIG_HOME=${copy_run}/config;XDG_STATE_HOME=${copy_run}/state;XDG_DATA_HOME=${copy_run}/data;XDG_CACHE_HOME=${copy_run}/cache;NIGHTCAP_CONFIG_ROOT=${copy_run}/config/nightcap;NIGHTCAP_STATE_ROOT=${copy_run}/state/nightcap;NIGHTCAP_CACHE_ROOT=${copy_run}/cache/nightcap")
  endforeach()
  # The messaging's own process can be killed too. What's asked of it afterwards is still answered.
  set(copy_run "${CMAKE_CURRENT_BINARY_DIR}/run_studio_copy_hub")
  set(copy_program "${copy_run}/RobloxStudio.app/Contents/MacOS/RobloxStudio")
  set(copy_hubs "for p in $(pgrep -f '[-]-studio-hub'); do grep -qzx 'XDG_STATE_HOME=${copy_run}/state' /proc/$p/environ 2>/dev/null")
  add_test(NAME nightcap_studio_copies_restart_lost_messaging COMMAND sh -c
    "rm -rf -- '${copy_run}' && mkdir -p '${copy_run}/RobloxStudio.app/Contents/MacOS' && cp '${fixture_dir}/studio_copy_outlives' '${copy_program}' && { '$<TARGET_FILE:nightcap>' --headless '${copy_program}' > '${copy_run}/out' 2>&1 & i=0; until grep -q 'second: menus' '${copy_run}/out' || [ $i -ge 200 ]; do sleep 0.1; i=$((i+1)); done; ${copy_hubs} && kill -9 $p && echo 'killed the messaging'; done; until grep -q 'third: finds' '${copy_run}/out' || [ $i -ge 400 ]; do sleep 0.1; i=$((i+1)); done; sleep 2; cat '${copy_run}/out'; ${copy_hubs} && echo 'messaging left running'; done; true; }")
  set_tests_properties(nightcap_studio_copies_restart_lost_messaging PROPERTIES
    PASS_REGULAR_EXPRESSION "killed the messaging.*second: finds first=1102\\..*second: checks in=0\\..*third: finds second=0\\."
    FAIL_REGULAR_EXPRESSION "messaging left running"
    TIMEOUT 60
    ENVIRONMENT "COPY_FIRST_CLOSES=kill;NIGHTCAP_KEYRING=0;HOME=${copy_run};XDG_CONFIG_HOME=${copy_run}/config;XDG_STATE_HOME=${copy_run}/state;XDG_DATA_HOME=${copy_run}/data;XDG_CACHE_HOME=${copy_run}/cache;NIGHTCAP_CONFIG_ROOT=${copy_run}/config/nightcap;NIGHTCAP_STATE_ROOT=${copy_run}/state/nightcap;NIGHTCAP_CACHE_ROOT=${copy_run}/cache/nightcap")
  add_dependencies(darwin_test darwin_fixture_studio_copy_outlives)
  nightcap_macho_fixture(darwin_fixture_studio_hub_lost
    SOURCES darwin/fixtures/studio_hub_lost.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/studio_hub_lost")
  set(copy_run "${CMAKE_CURRENT_BINARY_DIR}/run_studio_hub_lost")
  add_test(NAME nightcap_studio_copies_keep_their_links COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/run/studio_hub_lost.sh"
    "$<TARGET_FILE:nightcap>" "${fixture_dir}/studio_hub_lost" "${copy_run}")
  set_tests_properties(nightcap_studio_copies_keep_their_links PROPERTIES
    PASS_REGULAR_EXPRESSION "killed\nrunning: 1\nkilled\nrunning: 1\nkilled\nrunning: 1\ndeleted the socket\nrunning: 1\nended: 0\n.*first: last=120\\..*first: most came=1\\..*second: failed=0\\..*second: finds first=0\\..*first: told=0 of no senders=1\\..*first: finds second=0\\..*left running: 0"
    TIMEOUT 90
    ENVIRONMENT "NIGHTCAP_KEYRING=0;HOME=${copy_run};XDG_CONFIG_HOME=${copy_run}/config;XDG_STATE_HOME=${copy_run}/state;XDG_DATA_HOME=${copy_run}/data;XDG_CACHE_HOME=${copy_run}/cache;NIGHTCAP_CONFIG_ROOT=${copy_run}/config/nightcap;NIGHTCAP_STATE_ROOT=${copy_run}/state/nightcap;NIGHTCAP_CACHE_ROOT=${copy_run}/cache/nightcap")
  add_dependencies(darwin_test darwin_fixture_studio_hub_lost)
  nightcap_macho_fixture(darwin_fixture_studio_helper_path
    SOURCES darwin/fixtures/studio_helper_path.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/studio_helper_path")
  set(helper_run "${CMAKE_CURRENT_BINARY_DIR}/run_studio_helper")
  add_test(NAME nightcap_studio_names_a_helper_linux_can_run COMMAND sh -c
    "rm -rf -- '${helper_run}' && mkdir -p '${helper_run}' && cp '${fixture_dir}/studio_helper_path' '${helper_run}/RobloxStudio' && '$<TARGET_FILE:nightcap>' --headless '${helper_run}/RobloxStudio' && test -x '${helper_run}/data/nightcap/studio/StudioMCP' && cat '${helper_run}/data/nightcap/studio/StudioMCP'")
  set_tests_properties(nightcap_studio_names_a_helper_linux_can_run PROPERTIES
    PASS_REGULAR_EXPRESSION "helper=${helper_run}/data/nightcap/studio/StudioMCP found=1\nother=${helper_run}/content\n.*exec '$<TARGET_FILE:nightcap>' --studio-mcp"
    ENVIRONMENT "NIGHTCAP_KEYRING=0;HOME=${helper_run};XDG_CONFIG_HOME=${helper_run}/config;XDG_STATE_HOME=${helper_run}/state;XDG_DATA_HOME=${helper_run}/data;XDG_CACHE_HOME=${helper_run}/cache;NIGHTCAP_CONFIG_ROOT=${helper_run}/config/nightcap;NIGHTCAP_STATE_ROOT=${helper_run}/state/nightcap;NIGHTCAP_CACHE_ROOT=${helper_run}/cache/nightcap")
  add_dependencies(darwin_test darwin_fixture_studio_helper_path)
  nightcap_macho_fixture(darwin_fixture_studio_fflags
    SOURCES darwin/fixtures/studio_fflags.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/studio_fflags")
  set(fflags_run "${CMAKE_CURRENT_BINARY_DIR}/run_studio_fflags")
  set(fflags_program "${fflags_run}/RobloxStudio.app/Contents/MacOS/RobloxStudio")
  add_test(NAME nightcap_studio_reads_its_own_fflags COMMAND sh -c
    "rm -rf -- '${fflags_run}' && mkdir -p '${fflags_run}/RobloxStudio.app/Contents/MacOS' '${fflags_run}/config/nightcap/studio' && cp '${fixture_dir}/studio_fflags' '${fflags_program}' && printf '{\"FIntPlayerOnly\": 1}' > '${fflags_run}/config/nightcap/fflags.json' && printf '{\"FIntStudioOwn\": 7, \"FIntRbxStorageFCLocation\": 1}' > '${fflags_run}/config/nightcap/studio/fflags.json' && '$<TARGET_FILE:nightcap>' --headless '${fflags_program}'")
  set_tests_properties(nightcap_studio_reads_its_own_fflags PROPERTIES
    PASS_REGULAR_EXPRESSION "flags=.*\"FIntRbxStorageFCLocation\":\"?1\"?[,}].*\"FIntStudioOwn\":\"?7"
    FAIL_REGULAR_EXPRESSION "FIntPlayerOnly"
    TIMEOUT 60
    ENVIRONMENT "NIGHTCAP_KEYRING=0;HOME=${fflags_run};XDG_CONFIG_HOME=${fflags_run}/config;XDG_STATE_HOME=${fflags_run}/state;XDG_DATA_HOME=${fflags_run}/data;XDG_CACHE_HOME=${fflags_run}/cache;NIGHTCAP_CONFIG_ROOT=${fflags_run}/config/nightcap;NIGHTCAP_STATE_ROOT=${fflags_run}/state/nightcap;NIGHTCAP_CACHE_ROOT=${fflags_run}/cache/nightcap")
  add_dependencies(darwin_test darwin_fixture_studio_fflags)
  add_library(locale_preload MODULE darwin/locale_preload.cc)
  add_test(NAME nightcap_starts_in_c_locale COMMAND nightcap "${fixture_dir}/hello")
  set_tests_properties(nightcap_starts_in_c_locale PROPERTIES
    PASS_REGULAR_EXPRESSION "locale=C\\.\n"
    RESOURCE_LOCK nightcap_instance
    ENVIRONMENT "LD_PRELOAD=$<TARGET_FILE:locale_preload>;LC_ALL=C.UTF-8;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_locale;NIGHTCAP_CONFIG_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_locale/config;NIGHTCAP_STATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_locale/state;NIGHTCAP_CACHE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_locale/cache")
  add_dependencies(darwin_test darwin_fixture_hello nightcap)
  nightcap_macho_fixture(darwin_fixture_trap
    SOURCES darwin/fixtures/trap.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/trap")
  add_test(NAME nightcap_reports_a_trap COMMAND nightcap --headless "${fixture_dir}/trap")
  set_tests_properties(nightcap_reports_a_trap PROPERTIES
    PASS_REGULAR_EXPRESSION "nightcap: signal 5,.*rip 0x[0-9a-f]+  .*failed_check.*frame 0x[0-9a-f]+  .*main"
    RESOURCE_LOCK nightcap_instance
    ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_trap/config;XDG_STATE_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_trap/state;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_trap/data;XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_trap/cache;NIGHTCAP_CONFIG_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_trap/config/nightcap;NIGHTCAP_STATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_trap/state/nightcap")
  add_dependencies(darwin_test darwin_fixture_trap)
  nightcap_macho_fixture(darwin_fixture_exit_handler
    SOURCES darwin/fixtures/exit_handler.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/exit_handler")
  add_test(NAME nightcap_runs_exit_handlers COMMAND nightcap --headless "${fixture_dir}/exit_handler")
  set_tests_properties(nightcap_runs_exit_handlers PROPERTIES
    PASS_REGULAR_EXPRESSION "clean-up ran"
    FAIL_REGULAR_EXPRESSION "nightcap: signal"
    RESOURCE_LOCK nightcap_instance
    ENVIRONMENT "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_exit/config;XDG_STATE_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_exit/state;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_exit/data;XDG_CACHE_HOME=${CMAKE_CURRENT_BINARY_DIR}/run_exit/cache;NIGHTCAP_CONFIG_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_exit/config/nightcap;NIGHTCAP_STATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/run_exit/state/nightcap")
  add_dependencies(darwin_test darwin_fixture_exit_handler)
  nightcap_macho_fixture(darwin_fixture_handshake_probe
    SOURCES darwin/fixtures/handshake_probe.c
    LINK "${libsystem_tbd}"
    OUTPUT "${fixture_dir}/handshake_probe")
  add_dependencies(darwin_test darwin_fixture_handshake_probe)
  # A private runtime folder keeps the session's instance apart from any running Nightcap.
  set(mach_run "${CMAKE_CURRENT_BINARY_DIR}/run_mach")
  # A server that outlives the top process reports through mach-probe.txt; the log writer is gone.
  # The file is read once its last line is there, since the server writes it line by line.
  function(nightcap_mach_session name role mode pass)
    add_test(NAME mach_session_${name}
      COMMAND sh -c "r=$(mktemp -d /tmp/nightcap-mach.XXXXXX) && XDG_RUNTIME_DIR=\"$r\" \"$0\" --headless \"$1\" \"$2\" \"$1\" \"$3\"; case \"$3\" in exit|crash|abort) i=0; while ! grep -qE 'crash code|no-senders' \"$r/mach-probe.txt\" 2>/dev/null && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done; cat \"$r/mach-probe.txt\" 2>/dev/null;; esac; rm -rf -- \"$r\""
        $<TARGET_FILE:nightcap> "${fixture_dir}/handshake_probe" ${role} ${mode})
    set_tests_properties(mach_session_${name} PROPERTIES
      PASS_REGULAR_EXPRESSION "${pass}"
      TIMEOUT 30
      ENVIRONMENT "XDG_CONFIG_HOME=${mach_run}/config;XDG_STATE_HOME=${mach_run}/state;XDG_DATA_HOME=${mach_run}/data;XDG_CACHE_HOME=${mach_run}/cache;NIGHTCAP_CONFIG_ROOT=${mach_run}/config/nightcap;NIGHTCAP_STATE_ROOT=${mach_run}/state/nightcap")
  endfunction()
  nightcap_mach_session(handshake client basic "server: got 41.*server: got 42.*client: done")
  nightcap_mach_session(release client release "server: got 42.*server: no-senders")
  nightcap_mach_session(client_exits client exit "server: got 42.*server: no-senders")
  nightcap_mach_session(helper_exits top exit "server: no-senders.*top: done")
  nightcap_mach_session(server_dies client die "server: got 42.*client: got 43.*client: done")
  nightcap_mach_session(crash client crash
    "server: exception 1\nserver: code 1\nserver: address 16\nserver: flavor 7\nserver: state words 44\nserver: other task 1\nserver: code read 1\nserver: exception 10\nserver: crash signal 11\nserver: crash exception 1\nserver: crash code 1")
  nightcap_mach_session(suspend client suspend
    "server: other task 1\nserver: hub answers 1\nserver: threads read 1\nserver: marker read 1\nserver: marker region 1\nserver: 64-bit 1\nserver: image list 1\nserver: main header 1.*client: resumed 0\nclient: own task back 1.*decoy: marker read 1.*client: done")
  nightcap_mach_session(race client race "server: no-wait misses 0\nserver: kevent misses 0\n.*client: done")
  nightcap_mach_session(abort client abort "server: exception 10\nserver: crash signal 6\nserver: crash exception 0")
  if(NIGHTCAP_EXPORT_STRESS)
    add_executable(export_stress darwin/export_stress.cc)
    target_link_libraries(export_stress PRIVATE Nightcap::Darwin Nightcap::CompileOptions)
    target_include_directories(export_stress PRIVATE "${PROJECT_SOURCE_DIR}/src/darwin")
    add_dependencies(export_stress darwin_fixture_hello)
    add_test(NAME darwin_export_stress
      COMMAND export_stress "${fixture_dir}/hello" --known "${CMAKE_CURRENT_SOURCE_DIR}/darwin/export_stress_known.tsv")
    set_tests_properties(darwin_export_stress PROPERTIES
      TIMEOUT 1800
      ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0:handle_abort=1;UBSAN_OPTIONS=print_stacktrace=1")
  endif()
  if(NIGHTCAP_LIBCXX_FOUND)
    nightcap_macho_fixture(darwin_fixture_cxx_probe CXX
      SOURCES darwin/fixtures/cxx_probe.cc
      LINK "${NIGHTCAP_LIBCXX_DYLIB}" "${libsystem_tbd}"
      OUTPUT "${fixture_dir}/cxx_probe")
    add_dependencies(darwin_test darwin_fixture_cxx_probe)
    nightcap_macho_fixture(darwin_fixture_objc_exception_probe CXX OBJC
      SOURCES darwin/fixtures/objc_exception_probe.mm
      LINK "${NIGHTCAP_LIBCXX_DYLIB}" "${libobjc_tbd}" "${libsystem_tbd}"
      OUTPUT "${fixture_dir}/objc_exception_probe")
    add_dependencies(darwin_test darwin_fixture_objc_exception_probe)
    nightcap_macho_fixture(darwin_fixture_foundation_exception_probe CXX OBJC
      SOURCES darwin/fixtures/foundation_exception_probe.mm
      LINK "${NIGHTCAP_LIBCXX_DYLIB}" "${foundation_tbd}" "${corefoundation_tbd}" "${libobjc_tbd}" "${libsystem_tbd}"
      OUTPUT "${fixture_dir}/foundation_exception_probe")
    add_dependencies(darwin_test darwin_fixture_foundation_exception_probe)
    target_compile_definitions(darwin_test PRIVATE NIGHTCAP_DARWIN_ROOT="${NIGHTCAP_DARWIN_ROOT}")
  endif()
  target_compile_definitions(darwin_test PRIVATE
    NIGHTCAP_DARWIN_FIXTURE_DIR="${fixture_dir}")
  target_compile_definitions(macho_test PRIVATE
    NIGHTCAP_MACHO_FIXTURE_DIR="${fixture_dir}")
  target_compile_definitions(loader_test PRIVATE
    NIGHTCAP_MACHO_FIXTURE_DIR="${fixture_dir}")
endif()

gtest_discover_tests(macho_test)
gtest_discover_tests(loader_test)
gtest_discover_tests(darwin_test)

add_executable(vr_test vr/device_state_test.cc vr/runtime_choice_test.cc)
target_link_libraries(vr_test PRIVATE Nightcap::VrState Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(vr_test)

if(TARGET nightcap_vr)
  add_executable(vr_xr_test vr/headset_xr_test.cc)
  target_link_libraries(vr_xr_test PRIVATE Nightcap::Vr Nightcap::CompileOptions GTest::gtest_main)
  gtest_discover_tests(vr_xr_test)
endif()

add_executable(config_test
  config/bootstrap_test.cc
  config/load/file_test.cc
  config/load/network_test.cc
  config/load/overrides_test.cc
  config/client_settings_test.cc)
target_link_libraries(config_test PRIVATE
  Nightcap::Config
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(config_test)

add_executable(config_document_test
  config/yaml_document_test.cc
  config/yaml_document_property_test.cc
  config/template_test.cc
  config/config_file_test.cc
  config/config_file_fault_test.cc
  config/fflags_test.cc)
target_include_directories(config_document_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(config_document_test PRIVATE
  Nightcap::Config
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(config_document_test)

find_package(nlohmann_json REQUIRED)
add_executable(session_test
  session/client_log_test.cc
  session/game_status_test.cc
  session/game_watch_test.cc
  session/join_log_test.cc
  session/server_history_test.cc
  session/server_status_test.cc
  session/studio_recent_test.cc)
target_link_libraries(session_test PRIVATE
  Nightcap::GameSession
  nlohmann_json::nlohmann_json
  Nightcap::CompileOptions
  GTest::gtest_main)
if(NOT NIGHTCAP_CURL STREQUAL "OFF")
  find_package(CURL QUIET)
endif()
if(TARGET CURL::libcurl)
  target_sources(session_test PRIVATE session/discord_presence_test.cc)
endif()
gtest_discover_tests(session_test)

add_executable(server_info_test
  session/game_server_test.cc
  session/geo_test.cc
  session/hud_layout_test.cc
  session/live_config_test.cc
  session/overlay_config_test.cc
  session/ping_test.cc
  session/server_ping_test.cc
  session/session_stats_test.cc)
target_link_libraries(server_info_test PRIVATE
  Nightcap::GameSession
  Nightcap::CompileOptions
  GTest::gtest_main)
get_target_property(session_definitions nightcap_session INTERFACE_COMPILE_DEFINITIONS)
if("NIGHTCAP_HAS_SERVER_INFO_OVERLAY" IN_LIST session_definitions)
  target_sources(server_info_test PRIVATE
    session/hud_raster_test.cc
    session/server_info_overlay_test.cc)
  target_include_directories(server_info_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
endif()
gtest_discover_tests(server_info_test)

add_executable(runtime_base_test
  runtime/cli/parse_test.cc
  runtime/helper_program_test.cc
  runtime/launch_options_test.cc
  runtime/process/allocator_env_test.cc
  runtime/process/limits_test.cc
  runtime/process/scheduling_test.cc
  runtime/roblox_theme_test.cc)
target_link_libraries(runtime_base_test PRIVATE
  Nightcap::RuntimeSupport
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(runtime_base_test)

add_executable(runtime_support_test
  runtime/paths_test.cc
  runtime/roblox_cache_test.cc
  runtime/text_file_test.cc)
target_include_directories(runtime_support_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(runtime_support_test PRIVATE
  Nightcap::RuntimeSupport
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(runtime_support_test)

add_executable(diagnostics_test_helper diagnostics/test_helper.cc)
target_link_libraries(diagnostics_test_helper PRIVATE Nightcap::Diagnostics Nightcap::CompileOptions)
add_executable(diagnostics_test
  diagnostics/log_sanitizer_test.cc
  diagnostics/log_writer_test.cc
  diagnostics/session_log_test.cc
  diagnostics/support_bundle_test.cc)
target_include_directories(diagnostics_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
add_dependencies(diagnostics_test diagnostics_test_helper)
target_compile_definitions(diagnostics_test PRIVATE
  NIGHTCAP_DIAGNOSTICS_HELPER="$<TARGET_FILE:diagnostics_test_helper>")
target_link_libraries(diagnostics_test PRIVATE
  Nightcap::Diagnostics
  Nightcap::Instance
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(diagnostics_test)

add_executable(custom_font_test graphics/custom_font_test.cc)
target_link_libraries(custom_font_test PRIVATE
  Nightcap::CustomFont
  nlohmann_json::nlohmann_json
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(custom_font_test)

add_executable(desktop_test
  desktop/app_menu_test.cc
  desktop/link_handler_test.cc
  desktop/game_shortcut_test.cc
  desktop/studio_entry_test.cc
  desktop/appearance_test.cc
  desktop/browser_test.cc
  desktop/dialog_test.cc
  desktop/notification_test.cc)
target_include_directories(desktop_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(desktop_test PRIVATE Nightcap::Desktop Nightcap::CompileOptions GTest::gtest_main)
if(TARGET Nightcap::DesktopGio)
  target_link_libraries(desktop_test PRIVATE Nightcap::DesktopGio)
  target_compile_definitions(desktop_test PRIVATE NIGHTCAP_TEST_DESKTOP_GIO)
endif()
gtest_discover_tests(desktop_test)

add_executable(auth_test
  auth/cookie_jar_test.cc
  auth/credential_test.cc
  auth/keyring_test.cc
  auth/private_file_test.cc)
target_link_libraries(auth_test PRIVATE
  Nightcap::Auth
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(auth_test)

add_executable(instance_test
  instance/install_test.cc
  instance/instance_dir_test.cc
  instance/instance_lock_test.cc
  instance/launch_link_test.cc
  instance/spawn_test.cc
  instance/channel_test.cc
  instance/running_game_test.cc)
target_link_libraries(instance_test PRIVATE
  Nightcap::Instance
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(instance_test)

add_executable(perf_test
  perf/frame_rate_test.cc
  perf/saved_graphics_test.cc
  perf/game_mode_test.cc
  perf/cpu_cores_test.cc
  perf/memory_watch_test.cc
  perf/host_hardware_test.cc
  perf/trace_test.cc)
target_link_libraries(perf_test PRIVATE
  Nightcap::Perf
  Nightcap::Trace
  nlohmann_json::nlohmann_json
  Nightcap::CompileOptions
  GTest::gtest_main)
gtest_discover_tests(perf_test)

find_package(OpenSSL REQUIRED COMPONENTS Crypto)
add_executable(network_test
  network/proxy_test.cc
  network/ca_bundle_test.cc)
target_link_libraries(network_test PRIVATE
  Nightcap::Network
  OpenSSL::Crypto
  Nightcap::CompileOptions
  GTest::gtest_main)
if(TARGET Nightcap::NetworkGio)
  target_sources(network_test PRIVATE network/system_proxy_test.cc)
  target_link_libraries(network_test PRIVATE Nightcap::NetworkGio)
endif()
gtest_discover_tests(network_test)

if(NOT NIGHTCAP_CURL STREQUAL "OFF")
  find_package(CURL QUIET)
endif()
find_package(OpenSSL QUIET COMPONENTS SSL)
if(TARGET CURL::libcurl AND TARGET OpenSSL::SSL)
  add_executable(http_client_test network/http_client_test.cc)
  target_link_libraries(http_client_test PRIVATE
    Nightcap::Network
    OpenSSL::SSL
    OpenSSL::Crypto
    Nightcap::CompileOptions
    GTest::gtest_main)
  gtest_discover_tests(http_client_test)
endif()

add_executable(webview_test
  webview/protocol_test.cc
  webview/roblox_url_test.cc
  webview/hybrid_test.cc
  webview/navigation_holds_test.cc
  webview/cookie_sync_test.cc
  webview/host_environment_test.cc)
target_include_directories(webview_test PRIVATE "${PROJECT_SOURCE_DIR}/src/webview" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(webview_test PRIVATE
  Nightcap::WebViewCore
  Nightcap::CompileOptions
  GTest::gtest_main)
if(TARGET Nightcap::WebViewHost)
  add_executable(webview_fake_helper webview/fake_helper.cc)
  target_link_libraries(webview_fake_helper PRIVATE Nightcap::WebViewCore Nightcap::CompileOptions)
  target_sources(webview_test PRIVATE webview/host_test.cc webview/panel_test.cc webview/privileges_test.cc)
  target_link_libraries(webview_test PRIVATE Nightcap::WebViewHost)
  target_compile_definitions(webview_test PRIVATE NIGHTCAP_WEBVIEW_FAKE_HELPER="$<TARGET_FILE:webview_fake_helper>")
  add_dependencies(webview_test webview_fake_helper)
endif()
gtest_discover_tests(webview_test)
if(TARGET nightcap_webview_helper)
  add_executable(webview_helper_test webview/helper_test.cc)
  target_include_directories(webview_helper_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(webview_helper_test PRIVATE Nightcap::WebViewHost Nightcap::CompileOptions GTest::gtest_main)
  target_compile_definitions(webview_helper_test PRIVATE NIGHTCAP_WEBVIEW_HELPER_BINARY="$<TARGET_FILE:nightcap_webview_helper>")
  add_dependencies(webview_helper_test nightcap_webview_helper)
  gtest_discover_tests(webview_helper_test)
endif()

if(TARGET Nightcap::UpdateClient)
  add_executable(update_client_test update/client_test.cc)
  target_link_libraries(update_client_test PRIVATE
    Nightcap::UpdateClient
    Nightcap::CompileOptions
    GTest::gtest_main)
  gtest_discover_tests(update_client_test)
endif()

if(TARGET Nightcap::Platform)
  find_package(Threads REQUIRED)
  add_executable(platform_test
    platform/display_refresh_test.cc
    platform/mac_keys_test.cc
    platform/sdl_events_test.cc
    platform/video_driver_test.cc)
  target_link_libraries(platform_test PRIVATE
    Nightcap::Platform
    Nightcap::CompileOptions
    GTest::gtest_main
    Threads::Threads)
  gtest_discover_tests(platform_test)
endif()

if(TARGET Nightcap::Audio)
  find_package(Threads REQUIRED)
  add_executable(audio_test
    audio/capture_clock_test.cc
    audio/capture_lag_test.cc
    audio/device_setting_test.cc
    audio/host_audio_test.cc
    audio/pcm_format_test.cc
    audio/pull_request_test.cc)
  target_link_libraries(audio_test PRIVATE
    Nightcap::Audio
    SDL3::SDL3
    Nightcap::CompileOptions
    GTest::gtest_main
    Threads::Threads)
  gtest_discover_tests(audio_test PROPERTIES TIMEOUT 60)
endif()

if(TARGET Nightcap::WindowSupport)
  find_package(Threads REQUIRED)
  add_executable(window_test
    window/client_hook_test.cc
    window/held_motion_test.cc
    window/ime_test.cc
    window/mouse_grab_policy_test.cc
    window/mouse_grab_test.cc
    window/pan_jump_log_test.cc
    window/present_gate_test.cc
    window/steam_overlay_test.cc
    window/stock_cursors_test.cc
    window/theme_cursor_test.cc
    window/window_flags_test.cc)
  target_link_libraries(window_test PRIVATE
    Nightcap::WindowSupport
    Nightcap::CompileOptions
    GTest::gtest_main
    Threads::Threads)
  gtest_discover_tests(window_test)

endif()

add_executable(overlay_test
  overlay/border_test.cc overlay/editor_test.cc overlay/grid_test.cc overlay/saved_test.cc overlay/snap_test.cc
  overlay/spot_test.cc overlay/stack_test.cc overlay/input/feed_test.cc overlay/input/keys_overlay_test.cc
  overlay/input/pad_test.cc)
target_link_libraries(overlay_test PRIVATE Nightcap::Overlay Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(overlay_test)

if(TARGET Nightcap::Graphics)
  find_package(Threads REQUIRED)
  add_executable(graphics_test graphics/damage_test.cc graphics/overlay_plan_test.cc graphics/present_mode_policy_test.cc
    graphics/surface_commits_test.cc)
  target_link_libraries(graphics_test PRIVATE
    Nightcap::Graphics
    Nightcap::CompileOptions
    GTest::gtest_main
    Threads::Threads)
  if(TARGET Nightcap::VulkanPresentMode)
    target_sources(graphics_test PRIVATE graphics/vulkan_present_mode_test.cc)
    target_link_libraries(graphics_test PRIVATE Nightcap::VulkanPresentMode)
  endif()
  gtest_discover_tests(graphics_test)
endif()

if(TARGET Nightcap::TextureOverride)
  find_package(PNG REQUIRED)
  add_executable(texture_override_test
    graphics/texture_codec_test.cc
    graphics/texture_property_test.cc
    graphics/texture_override_test.cc
    graphics/texture_override_async_test.cc
    graphics/texture_override_first_use_test.cc
    graphics/texture_override_reload_test.cc)
  target_include_directories(texture_override_test PRIVATE "${PROJECT_SOURCE_DIR}/src/graphics/texture_override")
  target_link_libraries(texture_override_test PRIVATE
    Nightcap::TextureOverride
    Nightcap::CompileOptions
    GTest::gtest_main)
  gtest_discover_tests(texture_override_test)

  add_executable(texture_override_bench graphics/texture_override_bench.cc)
  target_include_directories(texture_override_bench PRIVATE "${PROJECT_SOURCE_DIR}/src/graphics/texture_override")
  target_link_libraries(texture_override_bench PRIVATE Nightcap::TextureOverride Nightcap::CompileOptions)
endif()

if(TARGET Nightcap::Vulkan)
  add_executable(vulkan_test graphics/vulkan_test.cc)
  target_link_libraries(vulkan_test PRIVATE
    Nightcap::Vulkan
    Nightcap::CompileOptions
    GTest::gtest_main)
  gtest_discover_tests(vulkan_test)
endif()

if(TARGET Nightcap::VulkanGpus)
  # The driver needs the dep by name, with no RUNPATH, and the dep sits where no linker looks.
  add_library(nightcap_test_driver_dep SHARED graphics/host_driver_dep.cc)
  set_target_properties(nightcap_test_driver_dep PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/host_driver_hidden")
  add_library(nightcap_test_driver SHARED graphics/host_driver.cc)
  target_link_libraries(nightcap_test_driver PRIVATE nightcap_test_driver_dep)
  set_target_properties(nightcap_test_driver PROPERTIES
    SKIP_BUILD_RPATH ON
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/host_driver")
  add_executable(host_vulkan_drivers_test graphics/host_vulkan_drivers_test.cc)
  add_dependencies(host_vulkan_drivers_test nightcap_test_driver)
  target_compile_definitions(host_vulkan_drivers_test PRIVATE
    NIGHTCAP_TEST_DRIVER="$<TARGET_FILE:nightcap_test_driver>"
    NIGHTCAP_TEST_DRIVER_DEP_DIR="$<TARGET_FILE_DIR:nightcap_test_driver_dep>"
    NIGHTCAP_TEST_DRIVER_DEP_NAME="$<TARGET_SONAME_FILE_NAME:nightcap_test_driver_dep>")
  target_link_libraries(host_vulkan_drivers_test PRIVATE
    Nightcap::VulkanGpus
    Nightcap::CompileOptions
    GTest::gtest_main
    ${CMAKE_DL_LIBS})
  gtest_discover_tests(host_vulkan_drivers_test)
endif()

add_executable(upscale_test upscale/camera_test.cc upscale/motion_budget_test.cc)
target_link_libraries(upscale_test PRIVATE Nightcap::UpscaleCamera Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(upscale_test)
if(TARGET Nightcap::Upscale)
  add_executable(sgsr2_test upscale/sgsr2_test.cc)
  target_link_libraries(sgsr2_test PRIVATE Nightcap::Upscale Nightcap::CompileOptions GTest::gtest_main)
  gtest_discover_tests(sgsr2_test)

  add_executable(smaa_test upscale/smaa_test.cc)
  target_link_libraries(smaa_test PRIVATE Nightcap::Upscale Nightcap::CompileOptions GTest::gtest_main)
  gtest_discover_tests(smaa_test)
endif()

if(TARGET Nightcap::Metal)
  add_executable(metal_test
    metal/bloom_scale_test.cc
    metal/buffer_twin_test.cc
    metal/character_motion_test.cc
    metal/command_test.cc
    metal/descriptor_cache_test.cc
    metal/draw_test.cc
    metal/encode_bench.cc
    metal/freer_test.cc
    metal/large_buffer_test.cc
    metal/metal_test.cc
    metal/present_pacing_test.cc
    metal/render_scale_test.cc
    metal/shader_test.cc)
  target_include_directories(metal_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
  # The draw tests assemble their shaders with LLVM.
  target_include_directories(metal_test SYSTEM PRIVATE "${NIGHTCAP_LLVM_INCLUDE_DIR}")
  target_link_libraries(metal_test PRIVATE "${NIGHTCAP_LLVM_LIBRARY}")
  if(NIGHTCAP_SHADER_PACK)
    target_compile_definitions(metal_test PRIVATE NIGHTCAP_SHADER_PACK="${NIGHTCAP_SHADER_PACK}")
  endif()
  target_link_libraries(metal_test PRIVATE
    Nightcap::Metal
    Nightcap::CompileOptions
    GTest::gtest_main)
  gtest_discover_tests(metal_test)
endif()

# Set NIGHTCAP_SHADER_PACK to the client's shaders_metal_osx.pack to run the
# shader tests over every shader it ships.
set(NIGHTCAP_SHADER_PACK "" CACHE FILEPATH "The Mac client's shaders_metal_osx.pack, for the shader tests")
add_executable(air_test air/flow_test.cc air/metallib_test.cc)
target_include_directories(air_test PRIVATE "${PROJECT_SOURCE_DIR}/src/air")
target_link_libraries(air_test PRIVATE
  Nightcap::Air
  Nightcap::CompileOptions
  GTest::gtest_main)
if(NIGHTCAP_SHADER_PACK)
  target_compile_definitions(air_test PRIVATE NIGHTCAP_SHADER_PACK="${NIGHTCAP_SHADER_PACK}")
endif()
get_target_property(air_translates nightcap_air NIGHTCAP_TRANSLATES)
if(air_translates)
  target_sources(air_test PRIVATE air/module_test.cc)
  # The translated shaders are checked with the SPIR-V validator.
  find_library(NIGHTCAP_SPIRV_TOOLS_LIBRARY NAMES SPIRV-Tools-shared SPIRV-Tools)
  find_path(NIGHTCAP_SPIRV_TOOLS_INCLUDE_DIR spirv-tools/libspirv.h)
  if(NIGHTCAP_SPIRV_TOOLS_LIBRARY AND NIGHTCAP_SPIRV_TOOLS_INCLUDE_DIR)
    target_sources(air_test PRIVATE air/translate_test.cc)
    target_include_directories(air_test SYSTEM PRIVATE "${NIGHTCAP_SPIRV_TOOLS_INCLUDE_DIR}")
    target_link_libraries(air_test PRIVATE "${NIGHTCAP_SPIRV_TOOLS_LIBRARY}")
  else()
    message(STATUS "Nightcap: no SPIRV-Tools; translated shaders are not validated")
  endif()
  target_include_directories(air_test SYSTEM PRIVATE "${NIGHTCAP_LLVM_INCLUDE_DIR}")
endif()
gtest_discover_tests(air_test)

if(TARGET Nightcap::Window)
  find_package(Threads REQUIRED)
  add_executable(window_host_test
    window/gl_overlay_test.cc
    window/gl_present_race_test.cc
    window/state_store_test.cc
    window/window_test.cc)
  target_link_libraries(window_host_test PRIVATE
    Nightcap::Window
    Nightcap::Graphics
    Nightcap::Overlay
    Nightcap::CompileOptions
    GTest::gtest_main
    Threads::Threads)
  gtest_discover_tests(window_host_test)

  find_package(X11 COMPONENTS Xtst)
  find_program(NIGHTCAP_XVFB Xvfb)
  find_package(Python3 COMPONENTS Interpreter)
  if(X11_FOUND AND X11_Xtst_FOUND AND NIGHTCAP_XVFB AND Python3_Interpreter_FOUND)
    add_executable(mouse_grab_sdl_test window/mouse_grab_sdl_test.cc)
    target_link_libraries(mouse_grab_sdl_test PRIVATE
      Nightcap::WindowSupport
      Nightcap::CompileOptions
      X11::X11
      X11::Xtst
      GTest::gtest_main)
    add_test(NAME mouse_grab_xvfb
      COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/window/run_xvfb_pointer_test.py"
        "${NIGHTCAP_XVFB}" "$<TARGET_FILE:mouse_grab_sdl_test>")
  else()
    message(STATUS "Nightcap: no X11/Xtst/Xvfb; the Xvfb pointer test is off")
  endif()
endif()

add_executable(run_test
  run/vr_flags_test.cc
  run/launch_flags_test.cc)
find_package(nlohmann_json REQUIRED)
target_link_libraries(run_test PRIVATE
  nightcap_client_patches nlohmann_json::nlohmann_json Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(run_test)

add_executable(cookie_storage_test
  run/cookie_storage_test.cc
  run/account_switch_test.cc
  ${CMAKE_SOURCE_DIR}/tools/run/cookie_storage.cc
  ${CMAKE_SOURCE_DIR}/tools/run/player/account_switch.cc)
target_include_directories(cookie_storage_test PRIVATE ${CMAKE_SOURCE_DIR}/tools/run)
target_link_libraries(cookie_storage_test PRIVATE
  Nightcap::Darwin Nightcap::Auth Nightcap::RuntimeSupport Nightcap::Desktop nlohmann_json::nlohmann_json
  Nightcap::CompileOptions GTest::gtest_main)
gtest_discover_tests(cookie_storage_test)

if(TARGET Nightcap::VulkanGpus)
  add_executable(renderer_test
    run/renderer_test.cc
    ${CMAKE_SOURCE_DIR}/tools/run/launch/client_flags.cc)
  target_include_directories(renderer_test PRIVATE ${CMAKE_SOURCE_DIR}/tools/run)
  target_compile_definitions(renderer_test PRIVATE NIGHTCAP_HAS_VULKAN_GPUS)
  target_link_libraries(renderer_test PRIVATE
    Nightcap::Darwin Nightcap::Graphics Nightcap::VulkanGpus Nightcap::Config Nightcap::RuntimeSupport
    Nightcap::CompileOptions GTest::gtest_main)
  gtest_discover_tests(renderer_test)
endif()

include(settings/tests.cmake)
include(ui/tests.cmake)

if(TARGET Nightcap::Update)
  find_package(CURL REQUIRED)
  pkg_check_modules(MINIZIP REQUIRED IMPORTED_TARGET minizip)
  add_executable(update_test
    update/zip_archive_test.cc
    update/config_catalog_test.cc
    update/store_test.cc
    update/roblox_test.cc
    update/flow_test.cc
    update/studio_test.cc
    update/cli_test.cc
    update/nightcap_install_test.cc
    update/nightcap_release_test.cc
    update/nightcap_product_test.cc)
  target_include_directories(update_test PRIVATE "${PROJECT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(update_test PRIVATE
    NIGHTCAP_SHIPPED_CATALOG="${PROJECT_SOURCE_DIR}/config/roblox_compatibility.json")
  target_link_libraries(update_test PRIVATE
    Nightcap::Update
    CURL::libcurl
    OpenSSL::Crypto
    PkgConfig::MINIZIP
    nlohmann_json::nlohmann_json
    Nightcap::CompileOptions
    GTest::gtest_main)
  if(TARGET nightcap-updater)
    add_dependencies(update_test nightcap-updater)
    target_compile_definitions(update_test PRIVATE NIGHTCAP_UPDATER_BINARY="$<TARGET_FILE:nightcap-updater>")
  endif()
  if(TARGET macho_fixture_executable)
    add_dependencies(update_test macho_fixture_executable)
    target_compile_definitions(update_test PRIVATE
      NIGHTCAP_MACHO_FIXTURE_DIR="${fixture_dir}")
  endif()
  gtest_discover_tests(update_test)

  add_executable(http_download_fixture update/downloader_fixture.cc)
  target_include_directories(http_download_fixture PRIVATE "${PROJECT_SOURCE_DIR}/src")
  target_link_libraries(http_download_fixture PRIVATE Nightcap::Update nlohmann_json::nlohmann_json Nightcap::CompileOptions)
  find_program(NIGHTCAP_TEST_PYTHON python3)
  find_program(NIGHTCAP_TEST_OPENSSL openssl)
  if(NIGHTCAP_TEST_PYTHON AND NIGHTCAP_TEST_OPENSSL)
    add_test(NAME HttpDownloadIntegrationTest.Resume
      COMMAND ${NIGHTCAP_TEST_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/update/http_download_integration_test.py
              $<TARGET_FILE:http_download_fixture> ${NIGHTCAP_TEST_OPENSSL})
  endif()
endif()

# Cross-check against llvm-objdump. Set NIGHTCAP_MACHO_SAMPLES to a list of
# real Mach-O files (for example the client's RobloxPlayer) to include them.
find_program(NIGHTCAP_LLVM_OBJDUMP NAMES llvm-objdump)
find_package(Python3 COMPONENTS Interpreter)
set(NIGHTCAP_MACHO_SAMPLES "" CACHE STRING "Extra Mach-O files to check against llvm-objdump")
if(NIGHTCAP_LLVM_OBJDUMP AND Python3_Interpreter_FOUND AND NIGHTCAP_MACHO_FIXTURES_FOUND)
  add_test(NAME macho_matches_objdump
    COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/macho/compare_with_objdump.py"
            $<TARGET_FILE:nightcap-macho-inspect> "${NIGHTCAP_LLVM_OBJDUMP}"
            "${fixture_dir}/fixture" "${fixture_dir}/libfixture.dylib" ${NIGHTCAP_MACHO_SAMPLES})
endif()

find_program(NIGHTCAP_BASH bash)
find_program(NIGHTCAP_OPENSSL openssl)
if(NIGHTCAP_BASH AND NIGHTCAP_OPENSSL)
  add_test(NAME install_script COMMAND "${NIGHTCAP_BASH}" "${CMAKE_CURRENT_SOURCE_DIR}/install/install_test.sh")
endif()

# src/darwin/generated must match a fresh run of the generator. Skips (77)
# without the fetched Apple headers or clang.
if(Python3_Interpreter_FOUND AND Python3_VERSION VERSION_GREATER_EQUAL 3.11)
  add_test(NAME darwin_generated_is_current
    COMMAND Python3::Interpreter -I "${PROJECT_SOURCE_DIR}/tools/darwin-gen/darwin_gen.py" check)
  set_tests_properties(darwin_generated_is_current PROPERTIES SKIP_RETURN_CODE 77)
  add_test(NAME darwin_ownership_rules
    COMMAND Python3::Interpreter -I "${CMAKE_CURRENT_SOURCE_DIR}/darwin/ownership_rules.py"
      "${PROJECT_SOURCE_DIR}/src/darwin")
endif()
