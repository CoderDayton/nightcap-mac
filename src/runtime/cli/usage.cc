// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/cli/options.h"

namespace nightcap::runtime {

std::string CommandLineUsage() {
  return "usage: nightcap [options] [<roblox-player: or roblox: link>]\n"
         "       nightcap [options] <executable> [args...]\n"
         "       nightcap --settings\n"
         "  With no executable, updates and runs the installed Roblox client. A link opens\n"
         "  in it, or in the Nightcap already running.\n\n"
         "options:\n"
         "  --headless             run without a window\n"
         "  --windowed             open a window even if config.yaml says headless\n"
         "  --graphics <backend>   metal (default) or opengl\n"
         "  --vr, --no-vr          play in an OpenXR headset, or on the desktop, this once\n"
         "  --launch-uri <link>    open a roblox-player: or roblox: link\n"
         "  --profile <file>       write a frame timing trace for ui.perfetto.dev\n"
         "  --continue             let calls to unbound imports return 0\n"
         "  --system-root <dir>    the Darwin system root the client loads from\n"
         "  --child                run a program the client spawned, under the session that started it\n"
         "  --settings             open Nightcap Settings\n"
         "  --version              print the version\n"
         "  --help, -h             print this help\n";
}

}
