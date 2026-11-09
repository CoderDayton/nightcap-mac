# Copyright 2026 CoderDayton and Nightcap contributors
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
  libsystem.cc
  locale.cc
  malloc_zone.cc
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

# Darwin code switches stacks and jumps across frames with no shadow stack of
# its own, so signal.cc never claims shadow-stack support. Linking it leaves
# the binary unmarked, even when the distro's flags ask for -fcf-protection.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  # GCC adds -fcf-protection levels together; none resets them.
  set_source_files_properties(signal.cc PROPERTIES COMPILE_OPTIONS "-fcf-protection=none;-fcf-protection=branch")
endif()

target_include_directories(nightcap_darwin PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_darwin
  PUBLIC Nightcap::Loader
  PRIVATE Nightcap::CompileOptions)
