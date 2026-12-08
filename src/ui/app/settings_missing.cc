// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>

#include "app/run.h"

namespace nightcap::ui {

int RunLauncher(const Arguments&, int&, char**) {
    std::fprintf(stderr, "[launcher] this build of Nightcap has the dialogs but not the launcher window\n");
    return kExitFailed;
}

}
