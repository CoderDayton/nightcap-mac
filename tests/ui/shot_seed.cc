// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/shot_seed.h"

#include <QColor>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>

#include <array>
#include <string>

#include "nightcap/desktop/dialog.h"
#include "support/scratch.h"
#include "ui/scratch_backend.h"

namespace nightcap::ui::testing {
namespace {

using test_support::WriteFile;

constexpr std::array<const char*, 6> kFaces = {"bk", "dn", "ft", "lf", "rt", "up"};

struct SeedSky {
    const char* name;
    const char* top;
    const char* bottom;
};

constexpr SeedSky kSkies[] = {
    {"Nebula", "#1b1040", "#c0408f"},
    {"Sunset", "#28306e", "#ff9a4d"},
    {"Aurora", "#06202e", "#3fe0a0"},
    {"Overcast", "#59626e", "#c9d0d8"}};

void WriteSky(const std::filesystem::path& library, const SeedSky& sky) {
    QImage face(256, 256, QImage::Format_RGB32);
    QPainter painter(&face);
    QLinearGradient gradient(0, 0, 0, 256);
    gradient.setColorAt(0, QColor(QLatin1String(sky.top)));
    gradient.setColorAt(1, QColor(QLatin1String(sky.bottom)));
    painter.fillRect(face.rect(), gradient);
    painter.end();
    const std::filesystem::path folder = library / sky.name;
    std::filesystem::create_directories(folder);
    for (const char* name : kFaces) {
        face.save(QString::fromStdString((folder / (std::string("sky512_") + name + ".png")).string()));
    }
}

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
    for (const SeedSky& sky : kSkies) WriteSky(root / "data" / "skies", sky);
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
