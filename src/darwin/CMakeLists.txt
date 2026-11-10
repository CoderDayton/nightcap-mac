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
  libobjc.cc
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
  foundation.cc
  foundation/fnd.h
  foundation/fnd_array.cc
  foundation/fnd_bundle.cc
  foundation/fnd_misc.cc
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
  foundation.cc corefoundation.cc foundation/fnd_bundle.cc foundation/fnd_misc.cc foundation/fnd_runloop.cc
  foundation/fnd_array.cc foundation/fnd_core.cc foundation/fnd_data.cc
  foundation/fnd_dictionary.cc foundation/fnd_extra.cc foundation/fnd_string.cc
  foundation/fnd_string_methods.cc foundation/fnd_system.cc foundation/fnd_value.cc)
set_source_files_properties(${_unwind_through} PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-fasynchronous-unwind-tables")

target_include_directories(nightcap_darwin PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_darwin
  PUBLIC Nightcap::Loader
  PRIVATE Nightcap::CompileOptions)
