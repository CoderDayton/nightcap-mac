// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>

#include "app/run.h"

namespace nightcap::ui {

int RunSettings(int&, char**) {
  std::fprintf(stderr, "[settings] this build of Nightcap has the dialogs but not the Settings window\n");
  return kExitFailed;
}

}
