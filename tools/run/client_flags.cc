// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "client_flags.h"

#include <stdlib.h>

#include <cstdio>

#include "nightcap/config/fflags.h"

namespace nightcap::run {

bool fflags_trace_enabled(const runtime::Environment& environment) {
  return runtime::enabled(environment, "NIGHTCAP_FFLAGS_TRACE") || runtime::enabled(environment, "NIGHTCAP_TRACE_ALL");
}

bool follow_opengl_flag(const runtime::Environment& environment, const runtime::Paths& paths) {
  if (environment.Get("NIGHTCAP_METAL")) return false;
  const config::FflagsMergeResult merged = config::LoadAndMergeFflagsFile(paths.config_root() / "fflags.json");
  if (!merged) return false;
  const auto flags = config::ValidateFflags(merged.json);
  if (!flags || !config::PrefersOpenGl(*flags)) return false;
  return ::setenv("NIGHTCAP_METAL", "0", 1) == 0;
}

void report_submitted_flags(std::string_view json) {
  const auto flags = config::ValidateFflags(json);
  if (!flags) {
    std::fprintf(stderr, "[nightcap] FFlags: could not list submitted names: %s\n", flags.error().message().c_str());
    return;
  }
  for (const auto& flag : *flags) std::fprintf(stderr, "[nightcap] FFlags: submitted %s\n", flag.first.c_str());
}

}
