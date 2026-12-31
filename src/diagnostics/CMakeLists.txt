# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(nlohmann_json REQUIRED)
add_library(nightcap_diagnostics STATIC
  crash_report.cc
  log_sanitizer.cc
  log_writer.cc
  process.cc
  session_log.cc
  support_bundle.cc
  support_watch.cc)
add_library(Nightcap::Diagnostics ALIAS nightcap_diagnostics)
target_include_directories(nightcap_diagnostics PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(nightcap_diagnostics
  PUBLIC Nightcap::RuntimeSupport
  PRIVATE Nightcap::Desktop Nightcap::Instance Nightcap::Perf nlohmann_json::nlohmann_json Nightcap::CompileOptions)
