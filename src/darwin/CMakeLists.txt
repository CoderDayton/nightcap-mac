# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

add_library(nightcap_darwin STATIC
  blocks.cc
  clock.h
  ctype.cc
  dispatch.cc
  dl.cc
  dyld.cc
  errno.cc
  errno.h
  event.cc
  file.cc
  file_overlay.cc
  futex.h
  generated/abi.h
  generated/forward.h
  generated/functions.cc
  generated/translate.h
  identity.cc
  identity.h
  images.h
  ipc.cc
  ipc_exception.cc
  ipc_msg.cc
  ipc_port.h
  ipc_ports.cc
  ipc_rights.cc
  ipc_state.cc
  libobjc.cc
  libsystem.cc
  locale.cc
  malloc_zone.cc
  memory_report.cc
  core_pinning.cc
  mach.cc
  mach.h
  mach_info.cc
  math.cc
  memory.cc
  misc.cc
  open_flags.h
  resource.cc
  stdio.cc
  net.cc
  foundation.cc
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
  corefoundation.cc
  foundation/fnd_core.cc
  foundation/fnd_data.cc
  foundation/fnd_dictionary.cc
  foundation/fnd_extra.cc
  foundation/fnd_string.cc
  foundation/fnd_string.h
  foundation/fnd_string_methods.cc
  foundation/fnd_system.cc
  foundation/fnd_value.cc
  objc_call.cc
  objc_call.h
  objc_class.cc
  objc_forward.cc
  objc_msgsend.cc
  objc_object.cc
  objc_runtime.h
  registry.h
  signal.cc
  sort.cc
  spawn.cc
  stdlib.cc
  string.cc
  sync.cc
  sysctl.cc
  system.cc
  thread.cc)
add_library(Nightcap::Darwin ALIAS nightcap_darwin)

target_sources(nightcap_darwin PRIVATE
  foundation/fnd_missing.cc carbon.cc opengl.cc coregraphics.cc iokit.cc security.cc coretext.cc coreaudio.cc coreaudio_types.h audiounit.cc audioconverter.cc corevideo.cc coremedia.cc videotoolbox.cc media_types.h forcefeedback.cc metal.cc metal.h webkit.cc systemconfiguration.cc coreservices.cc fsevents.cc mach_task.cc unix_extras.cc usr_libs.cc appkit.cc quartzcore.cc appkit/ak_app.cc appkit/ak_core.cc appkit/ak_gl.cc appkit/ak_headless.cc appkit/ak_misc.cc
  appkit/ak_nib.cc appkit/ak_window.cc)

# SDL3 carries audio, and AppKit's windows through Nightcap's window host;
# without the host only the headless backend exists.
if(TARGET Nightcap::Platform)
  target_link_libraries(nightcap_darwin PRIVATE Nightcap::Platform)
  target_sources(nightcap_darwin PRIVATE
    ${PROJECT_SOURCE_DIR}/src/audio/audio_sink.cc ${PROJECT_SOURCE_DIR}/src/audio/sdl_audio_sink.cc
    ${PROJECT_SOURCE_DIR}/src/audio/sdl_audio_capture.cc)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_SDL3=1)
endif()
if(TARGET Nightcap::Window)
  target_link_libraries(nightcap_darwin PRIVATE Nightcap::Window)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_WINDOW=1)
endif()
# Without the Vulkan path the client is never offered a Metal device.
if(TARGET Nightcap::Metal)
  target_link_libraries(nightcap_darwin PRIVATE Nightcap::Metal)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_METAL=1)
  target_sources(nightcap_darwin PRIVATE
    metal_command.cc metal_encoder.cc metal_layer.cc metal_layer.h metal_pipeline.cc metal_shader.cc)
  # Client code calls into these too; see _unwind_through below.
  set_source_files_properties(metal_command.cc metal_encoder.cc metal_layer.cc metal_pipeline.cc metal_shader.cc
    PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-fasynchronous-unwind-tables")
  if(TARGET Nightcap::TextureOverride)
    target_link_libraries(nightcap_darwin PRIVATE Nightcap::TextureOverride)
    target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_TEXTURE_OVERRIDES=1)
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
if(TARGET Nightcap::WebViewLauncher)
  target_link_libraries(nightcap_darwin PRIVATE Nightcap::WebViewLauncher Nightcap::RuntimeSupport)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_WEBVIEW=1)
endif()
if(TARGET CURL::libcurl)
  target_link_libraries(nightcap_darwin PRIVATE CURL::libcurl)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_CURL=1)
endif()

# The keychain can live in the desktop keyring (NIGHTCAP_USE_LIBSECRET=1); the default is a private file.
set(NIGHTCAP_LIBSECRET AUTO CACHE STRING "libsecret for the keychain: AUTO uses it when found, ON requires it, OFF skips it")
set_property(CACHE NIGHTCAP_LIBSECRET PROPERTY STRINGS AUTO ON OFF)
if(NOT NIGHTCAP_LIBSECRET STREQUAL "OFF")
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    if(NIGHTCAP_LIBSECRET STREQUAL "ON")
      pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
    else()
      pkg_check_modules(LIBSECRET QUIET IMPORTED_TARGET libsecret-1)
    endif()
  elseif(NIGHTCAP_LIBSECRET STREQUAL "ON")
    message(FATAL_ERROR "NIGHTCAP_LIBSECRET=ON needs pkg-config")
  endif()
endif()
if(TARGET PkgConfig::LIBSECRET)
  target_link_libraries(nightcap_darwin PRIVATE PkgConfig::LIBSECRET)
  target_compile_definitions(nightcap_darwin PRIVATE NIGHTCAP_HAVE_LIBSECRET=1)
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
# its own, so signal.cc never claims shadow-stack support. Linking it leaves
# the binary unmarked, even when the distro's flags ask for -fcf-protection.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  # GCC adds -fcf-protection levels together; none resets them.
  set_source_files_properties(signal.cc PROPERTIES COMPILE_OPTIONS "-fcf-protection=none;-fcf-protection=branch")
endif()

# An exception thrown through these frames needs CFI only: dyld.cc refuses host
# frames that carry a libstdc++ personality, which cannot read libunwind's
# context. Without -fexceptions their locals are not destroyed on the way out.
set(_unwind_through
  libobjc.cc objc_call.cc objc_class.cc objc_forward.cc objc_object.cc
  carbon.cc opengl.cc coregraphics.cc iokit.cc security.cc coretext.cc coreaudio.cc audiounit.cc audioconverter.cc corevideo.cc coremedia.cc videotoolbox.cc forcefeedback.cc metal.cc webkit.cc systemconfiguration.cc coreservices.cc fsevents.cc appkit.cc quartzcore.cc appkit/ak_app.cc appkit/ak_core.cc appkit/ak_gl.cc appkit/ak_misc.cc appkit/ak_nib.cc
  foundation/fnd_missing.cc foundation.cc corefoundation.cc foundation/fnd_bundle.cc foundation/fnd_url.cc foundation/fnd_net.cc foundation/fnd_files.cc foundation/fnd_tasks.cc foundation/fnd_misc.cc foundation/fnd_date_formatter.cc foundation/fnd_kvo.cc foundation/fnd_gamecontroller.cc foundation/fnd_coreml.cc foundation/fnd_capture.cc foundation/fnd_runloop.cc
  foundation/fnd_array.cc foundation/fnd_core.cc foundation/fnd_data.cc
  foundation/fnd_dictionary.cc foundation/fnd_extra.cc foundation/fnd_string.cc
  foundation/fnd_string_methods.cc foundation/fnd_system.cc foundation/fnd_value.cc)
set_source_files_properties(${_unwind_through} PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-fasynchronous-unwind-tables")

target_include_directories(nightcap_darwin PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_darwin
  PUBLIC Nightcap::Loader
  PRIVATE Nightcap::Trace Nightcap::CompileOptions)
