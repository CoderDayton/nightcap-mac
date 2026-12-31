// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace nightcap::runtime {

// Asks the client to quit through `ask`, and ends the process if it's still here 15 seconds later. Later calls do
// nothing.
void QuitClient(void (*ask)());

// SIGTERM, SIGINT and SIGHUP call `quit` on a thread of its own; a second one ends the process at once. `installed`
// hears of each signal taken, for a client that installs handlers over them; it may be null.
void InstallQuitSignals(void (*quit)(), void (*installed)(int signal));

}
