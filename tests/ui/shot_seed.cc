// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/shot_seed.h"

#include <string>

#include "nightcap/desktop/dialog.h"
#include "support/plist.h"
#include "support/scratch.h"
#include "ui/scratch_backend.h"

namespace nightcap::ui::testing {
namespace {

using test_support::WriteFile;

}

void SeedStudioFiles(const std::filesystem::path& root, int files) {
    constexpr const char* kNames[] = {"Obby prototype.rbxl", "Lobby.rbxlx", "Race track.rbxl"};
    std::vector<std::pair<std::string, test_support::PlistValue>> entries;
    for (int i = 0; i < files && i < 3; ++i) {
        const std::filesystem::path file = root / "home" / "Desktop" / kNames[i];
        WriteFile(file, "");
        const std::string key = "7rbxRecentFiles_v03." + std::to_string(i);
        entries.emplace_back(key + "name", file.string());
        // Seconds since 2001, so "a while ago" whenever the shots are taken.
        entries.emplace_back(key + "lastReadTime", test_support::PlistDate{800000000.0 - i * 86400});
    }
    // The second experience, opened between the first file and the second.
    entries.emplace_back("rbxRecentRobloxApiGames_v02_7.d0gameId", std::string("2"));
    entries.emplace_back("rbxRecentRobloxApiGames_v02_7.d0elastReadTime", test_support::PlistDate{800000000.0 - 43200});
    WriteFile(root / "home/Library/Preferences/com.Roblox.RobloxStudio.plist", test_support::BinaryPlist(entries));
}

void SeedExperiences(ExperiencesController& experiences, int mine) {
    experiences.set_fetch(
        [mine](const std::string& url, const std::atomic<bool>&) -> Result<std::optional<std::string>> {
            if (url.ends_with("canmanage"))
                return std::optional<std::string>(R"({"data":[{"id":7,"name":"Night Shift Studios"}]})");
            constexpr const char* kNames[] = {
                "Obby Shrink", "Glowseed Garden", "AI Lab Tycoon", "Lantern Harbour",
                "A very long experience name that cannot fit"};
            std::string data;
            const bool group = url.contains("/groups/");
            // Looked up by number: only the second experience is asked for.
            const bool named = url.contains("/multiget?");
            for (int i = named ? 1 : 0; i < (group ? 1 : named ? 2 : mine); ++i) {
                data +=
                    (data.empty() ? "" : ",") + std::string("{\"id\":") + std::to_string(group ? 100 : i + 1) +
                    ",\"rootPlaceId\":" + std::to_string(group ? 1000 : (i + 1) * 10) + ",\"name\":\"" +
                    (group ? "Group Arena" : kNames[i % 5]) + "\",\"privacyType\":\"" +
                    (i % 2 == 0 ? "Private" : "Public") + "\",\"updated\":\"2026-0" + std::to_string(9 - i % 9) +
                    "-01T00:00:00Z\",\"created\":\"2025-03-14T00:00:00Z\",\"description\":\"" +
                    (i % 2 == 0 ? "" : "Grow glowing seeds, trade them with friends and light up the whole island.") +
                    "\"}";
            }
            return std::optional<std::string>("{\"data\":[" + data + "]}");
        },
        [](const std::string& url, const std::atomic<bool>&) -> Result<std::string> {
            if (url.contains("games/votes")) return std::string(R"({"data":[{"id":2,"upVotes":912,"downVotes":88}]})");
            if (url.contains("/v1/games?"))
                return std::string(
                    R"({"data":[{"id":2,"playing":37,"visits":1284000,"favoritedCount":5200,"maxPlayers":12,)"
                    R"("genre_l1":"Simulation"}]})");
            return std::string();
        });
}

void SeedSettings(const std::filesystem::path& root) {
    WriteFile(root / "apps/io.github.CoderDayton.nightcap-mac.desktop", "[Desktop Entry]\nName=Nightcap\n");
    WriteFile(root / "apps/sober.desktop", "[Desktop Entry]\nName=Sober\n");
    WriteFile(root / "apps/mimeapps.list", "[Default Applications]\nx-scheme-handler/roblox-player=sober.desktop\n");
    WriteFile(ScratchConfigRoot(root) / "config.yaml",
              "version: 1\n"
              "graphics:\n"
              "  vsync: on\n"
              "  frame_rate_limit: 144\n"
              "  upscaler: sgsr2\n"
              "  sharpness: 70\n"
              "window:\n"
              "  width: 1600\n"
              "  height: 900\n"
              "overlay:\n"
              "  fps: true\n"
              "  location: true\n"
              "launch:\n"
              "  wrapper: gamescope -w 1440 -h 1080 -S stretch -f --\n"
              "  environment: |-\n"
              "    MESA_SHADER_CACHE_MAX_SIZE=4G\n"
              "    #RADV_PERFTEST=gpl\n"
              "    SDL_VIDEODRIVER=x11\n"
              "network:\n"
              "  proxy_host: 127.0.0.1\n"
              "  proxy_port: 8080\n"
              "integrations:\n"
              "  discord_rpc:\n"
              "    enabled: true\n"
              "    join:\n"
              "      enabled: true\n");
    WriteFile(ScratchConfigRoot(root) / "fflags.json",
              "{\n"
              "  \"FFlagDebugSkyGray\": true,\n"
              "  \"FIntDebugForceMSAASamples\": 4,\n"
              "  \"DFIntTaskSchedulerTargetFps\": 240\n"
              "}\n");
    WriteFile(root / "roblox" / "rbx-storage" / "a", std::string(3 * 1024 * 1024, 'x'));
    WriteFile(root / "state" / "logs" / "nightcap-1.log", "[run] started\n[run] stopped\n");
}

Arguments DialogArguments(Mode mode) {
    Arguments arguments;
    arguments.mode = mode;
    if (mode == Mode::kWarning) arguments.text = std::string();
    return arguments;
}

void FeedDialog(DialogSession& session, Mode mode) {
    if (mode == Mode::kProgress) {
        session.OnPacket(desktop::kPacketProgress, "Downloading Roblox… 48 of 112 MB");
        session.OnPacket(desktop::kPacketPercent, "43");
        return;
    }
    if (mode == Mode::kAlert) {
        session.OnPacket(desktop::kPacketHeading, "Roblox");
        session.OnPacket(desktop::kPacketMessage, "Failed to load settings.\n\nError Code: 1001");
        session.OnPacket(desktop::kPacketButton, "Retry");
        session.OnPacket(desktop::kPacketButton, "Cancel");
        session.OnPacket(desktop::kPacketFailure, QByteArray());
        return;
    }
    if (mode != Mode::kMonitor) return;
    session.OnPacket(desktop::kPacketMessage,
                     "Nightcap could not start Roblox.\n\n"
                     "[loader] dyld: symbol not found: _MTLCreateSystemDefaultDevice\n"
                     "[loader] in /RobloxPlayer.app/Contents/MacOS/RobloxPlayer\n"
                     "[run] exit status 134");
    session.OnPacket(desktop::kPacketLogFolder, "/tmp");
    session.OnPacket(desktop::kPacketFailure, QByteArray());
}

}
