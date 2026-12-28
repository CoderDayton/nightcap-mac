// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <cstring>

#include "app/arguments.h"
#include "app/run.h"
#include "nightcap/settings/vulkan_gpus.h"

int main(int argc, char** argv) {
    // Settings runs this to list GPUs without loading the Vulkan driver into the launcher.
    if (argc == 2 && std::strcmp(argv[1], nightcap::settings::kListGpusArgument) == 0)
        return nightcap::ui::RunGpuList();
    const nightcap::ui::Arguments arguments = nightcap::ui::ParseArguments(argc, argv);
    if (arguments.mode == nightcap::ui::Mode::kInvalid) {
        std::fprintf(
            stderr,
            "usage: nightcap_launcher [--page home|settings | --message [TEXT] | --warning [TEXT] | --monitor | "
            "--progress-monitor]\n");
        return nightcap::ui::kExitFailed;
    }
    if (arguments.mode == nightcap::ui::Mode::kColor) return nightcap::ui::RunColorPicker(argc, argv);
    if (arguments.mode == nightcap::ui::Mode::kFiles) return nightcap::ui::RunFileWindow(argc, argv);
    if (arguments.is_dialog()) return nightcap::ui::RunDialog(arguments, argc, argv);
    return nightcap::ui::RunLauncher(arguments, argc, argv);
}
