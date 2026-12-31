# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

add_library(nightcap_darwin STATIC
  registry.h
  generated/abi.h
  generated/forward.h
  generated/functions.cc
  generated/translate.h
  libsystem/blocks.cc
  libsystem/clock.h
  libsystem/core_pinning.cc
  libsystem/ctype.cc
  libsystem/dispatch.cc
  libsystem/atomic.cc
  libsystem/common_crypto.cc
  libsystem/dl.cc
  libsystem/dyld.cc
  libsystem/errno.cc
  libsystem/errno.h
  libsystem/event.cc
  libsystem/file.cc
  libsystem/file_overlay.cc
  libsystem/futex.h
  libsystem/identity.cc
  libsystem/identity.h
  libsystem/images.h
  libsystem/libsystem.cc
  libsystem/local_proxy.cc
  libsystem/local_proxy.h
  libsystem/locale.cc
  libsystem/malloc_zone.cc
  libsystem/math.cc
  libsystem/memory.cc
  libsystem/memory_report.cc
  libsystem/misc.cc
  libsystem/net.cc
  libsystem/sockaddr.h
  libsystem/open_flags.h
  libsystem/resource.cc
  libsystem/signal.cc
  libsystem/sort.cc
  libsystem/spawn.cc
  libsystem/stdio.cc
  libsystem/stdlib.cc
  libsystem/string.cc
  libsystem/sync.cc
  libsystem/sysctl.cc
  libsystem/sysv_ipc.cc
  libsystem/system.cc
  libsystem/thread.cc
  libsystem/unix_extras.cc
  libsystem/usr_libs.cc
  libsystem/libxml2.cc
  mach/ipc.cc
  mach/ipc_exception.cc
  mach/ipc_msg.cc
  mach/ipc_port.h
  mach/ipc_ports.cc
  mach/ipc_rights.cc
  mach/ipc_state.cc
  mach/ipc_hub.cc
  mach/ipc_link.cc
  mach/ipc_link.h
  mach/ipc_watch.cc
  mach/ipc_watch.h
  mach/ipc_wire.cc
  mach/ipc_wire.h
  mach/mach.cc
  mach/mach.h
  mach/mach_info.cc
  mach/mach_task.cc
  objc/libobjc.cc
  objc/objc_call.cc
  objc/objc_call.h
  objc/objc_class.cc
  objc/objc_forward.cc
  objc/objc_msgsend.cc
  objc/objc_object.cc
  objc/objc_runtime.h
  foundation/corefoundation.cc
  foundation/cf_attributed_string.cc
  foundation/cf_plist.cc
  foundation/cf_socket.cc
  foundation/cf_volumes.cc
  foundation/coreservices.cc
  foundation/diskarbitration.cc
  foundation/foundation.cc
  foundation/fsevents.cc
  foundation/security.cc
  foundation/security_system.cc
  foundation/security_tls.cc
  foundation/security_x509.cc
  foundation/security_x509.h
  foundation/systemconfiguration.cc
  foundation/cfnetwork.cc
  foundation/gss.cc
  foundation/network.cc
  foundation/uti.h
  foundation/fnd_uttype.cc
  foundation/fnd.h
  foundation/fnd_array.cc
  foundation/fnd_bundle.cc
  foundation/fnd_url.cc
  foundation/fnd_net.cc
  foundation/fnd_files.cc
  foundation/fnd_tasks.cc
  foundation/fnd_misc.cc
  foundation/fnd_date_formatter.cc
  foundation/fnd_kvo.cc
  foundation/fnd_gamecontroller.cc
  foundation/fnd_coreml.cc
  foundation/fnd_notifications.cc
  foundation/fnd_capture.cc
  foundation/fnd_runloop.cc
  foundation/fnd_core.cc
  foundation/fnd_data.cc
  foundation/fnd_dictionary.cc
  foundation/fnd_extra.cc
  foundation/fnd_string.cc
  foundation/fnd_string.h
  foundation/fnd_string_methods.cc
  foundation/fnd_system.cc
  foundation/fnd_value.cc
  foundation/fnd_missing.cc
  appkit/appkit.cc
  appkit/carbon.cc
  appkit/keyboard.cc
  appkit/keyboard.h
  appkit/ak_app.cc
  appkit/ak_core.cc
  appkit/ak_gl.cc
  appkit/ak_headless.cc
  appkit/ak_menu.cc
  appkit/ak_drag.cc
  appkit/ak_misc.cc
  appkit/ak_pasteboard.cc
  appkit/standard_icons.cc
  appkit/standard_icons.h
  appkit/ak_print.cc
  appkit/ak_qt.cc
  appkit/ak_qt.h
  appkit/ak_menu_names.cc
  appkit/ak_menu_names.h
  appkit/ak_title_row.cc
  appkit/ak_title_row.h
  appkit/ak_nib.cc
  appkit/ak_window.cc
  appkit/anti_afk/anti_afk.cc
  appkit/anti_afk/anti_afk.h
  graphics/coregraphics.cc
  graphics/cg.h
  graphics/cg_geometry.cc
  graphics/cg_color.cc
  graphics/image_io.cc
  graphics/cg_image.cc
  graphics/cg_context.cc
  coretext/coretext.cc
  coretext/ct_line.cc
  coretext/font_library.cc
  coretext/font_library.h
  coretext/graphics_font.cc
  coretext/text.h
  graphics/corevideo.cc
  graphics/metal.cc
  graphics/metal.h
  graphics/opengl.cc
  graphics/quartzcore.cc
  media/audioconverter.cc
  media/audiounit.cc
  media/capture.h
  media/coreaudio.cc
  media/coreaudio_types.h
  media/coremedia.cc
  media/media_types.h
  media/videotoolbox.cc
  input/forcefeedback.cc
  input/gamecontroller.h
  input/iokit.cc
  webkit/panel.cc
  webkit/panel.h
  webkit/webkit.cc
  webkit/webkit.h)
add_library(Nightcap::Darwin ALIAS nightcap_darwin)

# Test builds only: records every exported function for tests/darwin/export_stress.
if(NIGHTCAP_EXPORT_STRESS)
  target_compile_definitions(nightcap_darwin PUBLIC NIGHTCAP_EXPORT_STRESS=1)
endif()

# SDL3 carries audio, and AppKit's windows through Nightcap's window host;
# without the host only the headless backend exists.
if(TARGET Nightcap::Platform)
  target_link_libraries(nightcap_darwin PRIVATE Nightcap::Platform Nightcap::Audio)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_SDL3=1)
endif()
if(TARGET Nightcap::Window)
  target_link_libraries(nightcap_darwin PRIVATE Nightcap::Window Nightcap::Overlay)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_WINDOW=1)
endif()
# Without the Vulkan path the client is never offered a Metal device.
if(TARGET Nightcap::Metal)
  target_link_libraries(nightcap_darwin PRIVATE Nightcap::Metal)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_METAL=1)
  target_sources(nightcap_darwin PRIVATE
    graphics/metal_command.cc graphics/metal_encoder.cc graphics/metal_layer.cc graphics/metal_layer.h
    graphics/metal_pipeline.cc graphics/metal_shader.cc)
  # Client code calls into these too; see _unwind_through below.
  set_source_files_properties(graphics/metal_command.cc graphics/metal_encoder.cc graphics/metal_layer.cc
    graphics/metal_pipeline.cc graphics/metal_shader.cc
    PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-fasynchronous-unwind-tables")
  if(TARGET Nightcap::TextureOverride)
    target_link_libraries(nightcap_darwin PRIVATE Nightcap::TextureOverride)
    target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_TEXTURE_OVERRIDES=1)
    target_sources(nightcap_darwin PRIVATE graphics/opengl_textures.cc)
    set_source_files_properties(graphics/opengl_textures.cc
      PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-fasynchronous-unwind-tables")
  endif()
endif()

# NSURLSession and NSURLConnection use libcurl; without it requests fail.
set(NIGHTCAP_CURL AUTO CACHE STRING "libcurl for URL loading: AUTO uses it when found, ON requires it, OFF skips it")
set_property(CACHE NIGHTCAP_CURL PROPERTY STRINGS AUTO ON OFF)
if(NIGHTCAP_CURL STREQUAL "ON")
  find_package(CURL REQUIRED)
elseif(NOT NIGHTCAP_CURL STREQUAL "OFF")
  find_package(CURL QUIET)
endif()
if(TARGET Nightcap::WebViewHost)
  target_link_libraries(nightcap_darwin PUBLIC Nightcap::WebViewHost)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_WEBVIEW=1)
else()
  target_link_libraries(nightcap_darwin PUBLIC Nightcap::WebViewCore)
endif()
if(TARGET CURL::libcurl)
  target_link_libraries(nightcap_darwin PRIVATE CURL::libcurl)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_CURL=1)
endif()

target_link_libraries(nightcap_darwin PRIVATE Nightcap::Auth)
# /usr/lib/libz.1.dylib passes through to it; Roblox Studio's Qt needs it.
find_package(ZLIB REQUIRED)
target_link_libraries(nightcap_darwin PRIVATE ZLIB::ZLIB)

# CommonCrypto's CCCrypt; Security's TLS, certificates and trust.
find_package(OpenSSL REQUIRED COMPONENTS Crypto SSL)
target_link_libraries(nightcap_darwin PRIVATE OpenSSL::SSL OpenSSL::Crypto)

# CoreText lists and measures the installed fonts through these; without them it has none.
find_package(Fontconfig QUIET)
find_package(Freetype QUIET)
if(TARGET Fontconfig::Fontconfig AND TARGET Freetype::Freetype)
  target_link_libraries(nightcap_darwin PRIVATE Fontconfig::Fontconfig Freetype::Freetype)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_FONTS=1)
else()
  message(STATUS "Nightcap: CoreText needs fontconfig and FreeType; it reports no fonts without them")
endif()

# CoreGraphics bitmap contexts draw through cairo; without it they keep state and draw nothing.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(CAIRO QUIET IMPORTED_TARGET cairo)
endif()
if(TARGET PkgConfig::CAIRO)
  target_link_libraries(nightcap_darwin PRIVATE PkgConfig::CAIRO)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_CAIRO=1)
  set(NIGHTCAP_DARWIN_HAS_CAIRO ON CACHE INTERNAL "")
else()
  set(NIGHTCAP_DARWIN_HAS_CAIRO OFF CACHE INTERNAL "")
  message(STATUS "Nightcap: CoreGraphics draws through cairo; its bitmap contexts stay blank without it")
endif()

# AudioConverter's AAC and VideoToolbox's H.264/HEVC are libavcodec's; without it they fail to open.
set(NIGHTCAP_FFMPEG AUTO CACHE STRING "libavcodec for AAC, H.264 and HEVC: AUTO uses it when found, ON requires it, OFF skips it")
set_property(CACHE NIGHTCAP_FFMPEG PROPERTY STRINGS AUTO ON OFF)
if(NOT NIGHTCAP_FFMPEG STREQUAL "OFF")
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    if(NIGHTCAP_FFMPEG STREQUAL "ON")
      pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavutil libswscale)
    else()
      pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET libavcodec libavutil libswscale)
    endif()
  elseif(NIGHTCAP_FFMPEG STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_FFMPEG=ON needs pkg-config")
  endif()
endif()
if(TARGET PkgConfig::FFMPEG)
  target_link_libraries(nightcap_darwin PRIVATE PkgConfig::FFMPEG)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_FFMPEG=1)
endif()

# Darwin code switches stacks and jumps across frames with no shadow stack of
# its own, so libsystem/signal.cc never claims shadow-stack support. Linking it leaves
# the binary unmarked, even when the distro's flags ask for -fcf-protection.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  # GCC adds -fcf-protection levels together; none resets them.
  set_source_files_properties(libsystem/signal.cc PROPERTIES COMPILE_OPTIONS "-fcf-protection=none;-fcf-protection=branch")
endif()

# An exception thrown through these frames needs CFI only: libsystem/dyld.cc refuses host
# frames that carry a libstdc++ personality, which cannot read libunwind's
# context. Without -fexceptions their locals are not destroyed on the way out.
set(_unwind_through
  objc/libobjc.cc objc/objc_call.cc objc/objc_class.cc objc/objc_forward.cc objc/objc_object.cc
  appkit/appkit.cc appkit/carbon.cc appkit/ak_app.cc appkit/ak_core.cc appkit/ak_drag.cc appkit/ak_gl.cc appkit/ak_misc.cc appkit/ak_nib.cc appkit/ak_menu.cc appkit/ak_menu_names.cc appkit/ak_pasteboard.cc appkit/ak_print.cc appkit/ak_qt.cc appkit/ak_title_row.cc
  graphics/opengl.cc graphics/coregraphics.cc graphics/cg_geometry.cc graphics/cg_context.cc graphics/cg_color.cc coretext/coretext.cc coretext/ct_line.cc coretext/graphics_font.cc graphics/corevideo.cc graphics/metal.cc graphics/quartzcore.cc
  media/coreaudio.cc media/audiounit.cc media/audioconverter.cc media/coremedia.cc media/videotoolbox.cc
  input/iokit.cc input/forcefeedback.cc webkit/panel.cc webkit/webkit.cc
  foundation/security.cc foundation/security_system.cc foundation/security_tls.cc foundation/security_x509.cc
  foundation/systemconfiguration.cc foundation/cfnetwork.cc foundation/network.cc foundation/coreservices.cc foundation/fsevents.cc foundation/fnd_uttype.cc
  foundation/fnd_missing.cc foundation/foundation.cc foundation/corefoundation.cc foundation/fnd_bundle.cc foundation/fnd_url.cc foundation/fnd_net.cc foundation/fnd_files.cc foundation/fnd_tasks.cc foundation/fnd_misc.cc foundation/fnd_date_formatter.cc foundation/fnd_kvo.cc foundation/fnd_gamecontroller.cc foundation/fnd_coreml.cc foundation/fnd_capture.cc foundation/fnd_runloop.cc
  foundation/fnd_array.cc foundation/fnd_core.cc foundation/fnd_data.cc
  foundation/cf_attributed_string.cc foundation/cf_plist.cc foundation/cf_socket.cc foundation/cf_volumes.cc
  foundation/fnd_dictionary.cc foundation/fnd_extra.cc foundation/fnd_string.cc
  foundation/fnd_string_methods.cc foundation/fnd_system.cc foundation/fnd_value.cc)
set_source_files_properties(${_unwind_through} PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-fasynchronous-unwind-tables")

target_include_directories(nightcap_darwin
  PUBLIC "${PROJECT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nightcap_darwin
  PUBLIC Nightcap::Loader
  PRIVATE Nightcap::Trace Nightcap::CompileOptions)
