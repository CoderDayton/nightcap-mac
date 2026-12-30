# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Threads REQUIRED)
find_package(nlohmann_json REQUIRED)
add_library(nightcap_custom_font STATIC custom_font.cc)
add_library(Nightcap::CustomFont ALIAS nightcap_custom_font)
target_include_directories(nightcap_custom_font PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_custom_font
  PRIVATE Nightcap::RuntimeSupport nlohmann_json::nlohmann_json Nightcap::CompileOptions)

find_package(PNG QUIET)
if(TARGET PNG::PNG)
  add_library(nightcap_texture_override STATIC
    texture_override/bc_decode.cc
    texture_override/catalog.cc
    texture_override/dump_worker.cc
    texture_override/folder_watch.cc
    texture_override/png_io.cc
    texture_override/resample.cc
    texture_override/session.cc)
  add_library(Nightcap::TextureOverride ALIAS nightcap_texture_override)
  target_include_directories(nightcap_texture_override PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_link_libraries(nightcap_texture_override
    PUBLIC Threads::Threads
    PRIVATE PNG::PNG Nightcap::CompileOptions)
else()
  message(STATUS "Nightcap: texture overrides need libpng; not built")
endif()

add_library(nightcap_graphics STATIC present_mode_policy.cc overlay_source.cc pacing.cc)
add_library(Nightcap::Graphics ALIAS nightcap_graphics)
target_include_directories(nightcap_graphics PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_graphics PRIVATE Nightcap::Trace Nightcap::CompileOptions)

if(TARGET SDL3::SDL3)
  add_library(nightcap_x11 STATIC x11_clear_popup.cc x11_client.cc x11_held_cursor.cc)
  add_library(Nightcap::X11 ALIAS nightcap_x11)
  target_include_directories(nightcap_x11 PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_link_libraries(nightcap_x11 PUBLIC SDL3::SDL3 PRIVATE ${CMAKE_DL_LIBS} Nightcap::CompileOptions)
endif()

find_package(Vulkan QUIET)
if(NOT TARGET Vulkan::Headers)
  message(STATUS "Nightcap: no Vulkan headers; the Vulkan path is not built")
  return()
endif()

add_library(nightcap_vulkan_present STATIC vulkan_present_mode.cc)
add_library(Nightcap::VulkanPresentMode ALIAS nightcap_vulkan_present)
target_link_libraries(nightcap_vulkan_present
  PUBLIC Nightcap::Graphics Vulkan::Headers
  PRIVATE Nightcap::CompileOptions)

if(TARGET Vulkan::Vulkan)
  add_library(nightcap_vulkan_gpus STATIC vulkan_gpus.cc host_vulkan_drivers.cc)
  add_library(Nightcap::VulkanGpus ALIAS nightcap_vulkan_gpus)
  target_include_directories(nightcap_vulkan_gpus PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_link_libraries(nightcap_vulkan_gpus
    PUBLIC Vulkan::Vulkan
    PRIVATE nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS} Nightcap::CompileOptions)
endif()

find_package(VulkanMemoryAllocator CONFIG QUIET)
# VMA is one header, and Arch keeps it in the AUR: without a system copy, the release tag is
# fetched by checksum (the Flatpak pins the same one), or read from NIGHTCAP_VMA_SOURCE_DIR.
set(NIGHTCAP_VMA_SOURCE_DIR "" CACHE PATH "Unpacked VulkanMemoryAllocator 3.5.0, used when the system has none")
if(NOT TARGET GPUOpen::VulkanMemoryAllocator)
  set(_vma_dir "${NIGHTCAP_VMA_SOURCE_DIR}")
  if(NOT _vma_dir)
    set(_vma_dir "${PROJECT_BINARY_DIR}/_deps/VulkanMemoryAllocator-3.5.0")
    if(NOT EXISTS "${_vma_dir}/include/vk_mem_alloc.h")
      set(_vma_archive "${PROJECT_BINARY_DIR}/_deps/VulkanMemoryAllocator-3.5.0.tar.gz")
      file(DOWNLOAD
        "https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/archive/refs/tags/v3.5.0.tar.gz"
        "${_vma_archive}"
        EXPECTED_HASH SHA256=c5f3db848fca9cb9726b41f256cc3007773321fa92a86d1e0902e66474e8a9e3
        STATUS _vma_status)
      list(GET _vma_status 0 _vma_code)
      if(_vma_code EQUAL 0)
        file(ARCHIVE_EXTRACT INPUT "${_vma_archive}" DESTINATION "${PROJECT_BINARY_DIR}/_deps")
      endif()
    endif()
  endif()
  if(EXISTS "${_vma_dir}/include/vk_mem_alloc.h")
    add_library(GPUOpen::VulkanMemoryAllocator INTERFACE IMPORTED GLOBAL)
    target_include_directories(GPUOpen::VulkanMemoryAllocator SYSTEM INTERFACE "${_vma_dir}/include")
  endif()
endif()
if(NOT TARGET Vulkan::Vulkan OR NOT TARGET SDL3::SDL3 OR NOT TARGET GPUOpen::VulkanMemoryAllocator)
  message(STATUS "Nightcap: the Vulkan path needs the Vulkan loader, SDL3 and VulkanMemoryAllocator; not built")
  return()
endif()

add_library(nightcap_vma STATIC vulkan_allocator.cc)
target_link_libraries(nightcap_vma PUBLIC Vulkan::Vulkan GPUOpen::VulkanMemoryAllocator)
target_compile_options(nightcap_vma PRIVATE -w)

add_library(nightcap_vulkan STATIC
  dead_keys.cc
  overlay_compositor.cc
  present_scaler.cc
  view_surfaces.cc
  vulkan_device.cc
  vulkan_swapchain.cc
  attached_window.cc
  wayland_client.cc
  wayland_subsurfaces.cc
  window_activation.cc
  window_drag.cc
  window_looks.cc
  x11_attached_window.cc
  x11_cutout.cc
  x11_subwindows.cc
  x11_window_drag.cc)
add_library(Nightcap::Vulkan ALIAS nightcap_vulkan)
target_link_libraries(nightcap_vulkan
  PUBLIC Nightcap::VulkanPresentMode Nightcap::VulkanGpus Vulkan::Vulkan SDL3::SDL3 nightcap_vma
  PRIVATE Nightcap::X11 Nightcap::Trace ${CMAKE_DL_LIBS} Nightcap::CompileOptions)
