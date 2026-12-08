// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/cli/options.h"

namespace nightcap::runtime {

std::string CommandLineUsage() {
    return "usage: nightcap [options] [<roblox-player: or roblox: link>]\n"
           "       nightcap [options] <executable> [args...]\n"
           "       nightcap --launcher | --settings\n"
           "       nightcap [--add-to-app-menu] [--open-roblox-links]\n"
           "  With nothing else, opens the launcher (or, with launcher.open_game_directly,\n"
           "  updates and runs the installed Roblox client). A link opens in the client, or in\n"
           "  the Nightcap already running.\n\n"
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
           "  --play                 start the game, not the launcher\n"
           "  --launcher             open the launcher on Home\n"
           "  --settings             open the launcher on its settings pages\n"
           "  --add-to-app-menu      AppImage: add this copy to the app menu (runtime.app_menu_entry)\n"
           "  --open-roblox-links    make Nightcap open roblox-player: and roblox: links from the website\n"
           "  --version              print the version\n"
           "  --help, -h             print this help\n";
}

}
