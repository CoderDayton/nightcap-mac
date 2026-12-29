// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "bridge/backend.h"
#include "bridge/value_convert.h"
#include "support/environment.h"
#include "support/scratch.h"

namespace nightcap::ui::testing {

class FakeAudio : public settings::AudioDeviceSource {
public:
    Result<std::vector<std::string>> Names(settings::DeviceKind kind) override {
        if (fails) return fail("no audio server");
        return kind == settings::DeviceKind::kOutput ? outputs : inputs;
    }

    std::vector<std::string> outputs{"Speakers", "Headset"};
    std::vector<std::string> inputs{"Microphone"};
    bool fails = false;
};

class FakeGpus : public settings::GpuSource {
public:
    Result<std::vector<settings::DeviceOption>> List() override { return gpus; }

    std::vector<settings::DeviceOption> gpus{
        {"AMD Radeon 780M@00000000000000000000000000000abc", "AMD Radeon 780M"},
        {"NVIDIA GeForce RTX 4060 Laptop GPU@0a1b2c3d4e5f60718293a4b5c6d7e8f9", "NVIDIA GeForce RTX 4060 Laptop GPU"}};
};

inline std::filesystem::path ScratchConfigRoot(const std::filesystem::path& root) {
    return root / "config" / "nightcap";
}

inline BackendOptions ScratchOptions(const std::filesystem::path& root,
                                     std::shared_ptr<settings::AudioDeviceSource> audio) {
    BackendOptions options;
    options.config = {ScratchConfigRoot(root) / "config.yaml", {}, {}, 100};
    options.fflags = settings::FFlagsFiles::In(ScratchConfigRoot(root));
    options.asset_overlay = root / "data" / "assets";
    options.cache = {root / "roblox", root / "player" / "Roblox", root / "roblox.lock"};
    options.config_root = ScratchConfigRoot(root);
    options.font_dir = root / "data" / "custom_font";
    options.replacements_dir = root / "data" / "replacements";
    options.logs_root = root / "state" / "logs";
    options.texture_overrides = root / "data" / "textures";
    options.data_root = root / "data";
    options.server_history = root / "state" / "servers.json";
    options.home = root / "home";
    options.studio_preferences = root / "home/Library/Preferences/com.Roblox.RobloxStudio.plist";
    options.online = false;
    options.icon_theme_root = root / "icons" / "hicolor";
    options.links = {
        {root / "config" / "mimeapps.list", root / "apps" / "mimeapps.list"},
        root / "config" / "mimeapps.list",
        {root / "apps"},
        {root / "apps" / "io.github.CoderDayton.nightcap-mac.desktop"}};
    test_support::WriteFile(options.links.entries.front(), "[Desktop Entry]\nName=Nightcap\n");
    options.game_program = root / "bin" / "nightcap";
    options.studio_entry.entry = root / "apps" / "io.github.CoderDayton.nightcap-mac-studio.desktop";
    options.studio_entry.program = options.game_program;
    options.shortcuts.applications = root / "apps";
    options.shortcuts.desktop = root / "home" / "Desktop";
    options.shortcuts.icons = options.data_root / "shortcuts";
    options.shortcuts.program = options.game_program;
    for (const char* tool : {"claude", "codex"}) {
        const std::filesystem::path program = root / "home" / ".local" / "bin" / tool;
        test_support::WriteFile(program, "#!/bin/sh\n");
        std::filesystem::permissions(program, std::filesystem::perms::owner_all);
    }
    options.studio_mcp =
        StudioMcpSetup::Find(test_support::MapEnvironment({{"HOME", (root / "home").string()}}), options.game_program);
    options.studio_mcp.command = {QStringLiteral("nightcap"), QStringLiteral("--studio-mcp")};
    options.audio = std::move(audio);
    options.gpus = std::make_shared<FakeGpus>();
    return options;
}

}
