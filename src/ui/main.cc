// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>

#include "app/arguments.h"
#include "app/run.h"

int main(int argc, char** argv) {
  const nightcap::ui::Arguments arguments = nightcap::ui::ParseArguments(argc, argv);
  if (arguments.mode == nightcap::ui::Mode::kInvalid) {
    std::fprintf(stderr,
                 "usage: nightcap_launcher [--page home|settings | --message [TEXT] | --warning [TEXT] | --monitor | "
                 "--progress-monitor]\n");
    return nightcap::ui::kExitFailed;
  }
  if (arguments.is_dialog()) return nightcap::ui::RunDialog(arguments, argc, argv);
  return nightcap::ui::RunLauncher(arguments, argc, argv);
}
