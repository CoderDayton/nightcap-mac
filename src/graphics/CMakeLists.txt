# Copyright 2026 CoderDayton
# SPDX-License-Identifier: Apache-2.0

find_package(Threads REQUIRED)
add_library(nightcap_trace STATIC chrome_trace_writer.cc)
add_library(Nightcap::Trace ALIAS nightcap_trace)
target_include_directories(nightcap_trace PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_trace PUBLIC Threads::Threads PRIVATE Nightcap::CompileOptions)

find_package(nlohmann_json REQUIRED)
add_library(nightcap_custom_font STATIC custom_font.cc)
add_library(Nightcap::CustomFont ALIAS nightcap_custom_font)
target_include_directories(nightcap_custom_font PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_custom_font
  PRIVATE Nightcap::RuntimeSupport nlohmann_json::nlohmann_json Nightcap::CompileOptions)

find_package(PNG QUIET)
if(TARGET PNG::PNG)
  add_library(nightcap_texture_override STATIC texture_override.cc)
  add_library(Nightcap::TextureOverride ALIAS nightcap_texture_override)
  target_include_directories(nightcap_texture_override PUBLIC "${PROJECT_SOURCE_DIR}/include")
  target_link_libraries(nightcap_texture_override PRIVATE PNG::PNG Nightcap::CompileOptions)
else()
  message(STATUS "Nightcap: texture overrides need libpng; not built")
endif()

# Present-mode policy from Nightcap 0.x. It names Vulkan present modes, so it
# needs the Vulkan headers.
find_package(Vulkan QUIET)
if(NOT TARGET Vulkan::Headers)
  message(STATUS "Nightcap: no Vulkan headers; the SDL window is not built")
  return()
endif()

add_library(nightcap_graphics STATIC present_mode_policy.cc overlay_source.cc pacing.cc)
add_library(Nightcap::Graphics ALIAS nightcap_graphics)
target_include_directories(nightcap_graphics PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_graphics
  PUBLIC Vulkan::Headers
  PRIVATE Nightcap::CompileOptions)

# The Vulkan device and window swapchain that Metal presents through.
find_package(VulkanMemoryAllocator CONFIG QUIET)
if(NOT TARGET Vulkan::Vulkan OR NOT TARGET SDL3::SDL3 OR NOT TARGET GPUOpen::VulkanMemoryAllocator)
  message(STATUS "Nightcap: the Vulkan path needs the Vulkan loader, SDL3 and VulkanMemoryAllocator; not built")
  return()
endif()

add_library(nightcap_vma STATIC vulkan_allocator.cc)
target_link_libraries(nightcap_vma PUBLIC Vulkan::Vulkan GPUOpen::VulkanMemoryAllocator)
target_compile_options(nightcap_vma PRIVATE -w)

add_library(nightcap_vulkan STATIC
  overlay_compositor.cc
  vulkan_device.cc
  vulkan_swapchain.cc)
add_library(Nightcap::Vulkan ALIAS nightcap_vulkan)
target_link_libraries(nightcap_vulkan
  PUBLIC Nightcap::Graphics Vulkan::Vulkan SDL3::SDL3 nightcap_vma
  PRIVATE Nightcap::Trace Nightcap::CompileOptions)
