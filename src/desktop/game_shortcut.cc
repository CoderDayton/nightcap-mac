// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/game_shortcut.h"

#include <cstddef>
#include <string_view>
#include <system_error>

#include "hidden_entry.h"
#include "nightcap/identity.h"
#include "nightcap/runtime/text_file.h"
#include "text_lines.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;

// The Nightcap command the shortcut was written with; a differing Exec is the user's own.
constexpr std::string_view kCommandKey = "X-Nightcap-Command";
constexpr std::string_view kPlaceKey = "X-Nightcap-Place";
constexpr std::size_t kEntryLimit = 64 * 1024;
constexpr std::size_t kIconLimit = 4 * 1024 * 1024;

std::string file_prefix() { return std::string(kAppId) + ".place-"; }

// One line of a desktop entry: a line break in `text` would start a key of its own.
std::string string_value(std::string_view text) {
    std::string value;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '\\') value += '\\';
        value += byte < 0x20 || byte == 0x7f ? ' ' : c;
    }
    return std::string(trim(value));
}

Result<std::string> exec_line(const std::string& command, std::string_view place) {
    NIGHTCAP_TRY(link, exec_argument("roblox://experiences/start?placeId=" + std::string(place)));
    return command + " " + link;
}

// Plasma asks before it starts a desktop file that isn't executable.
Result<void> write_shortcut(const fs::path& file, std::string_view text) {
    NIGHTCAP_TRY_VOID(write_file(file, text));
    std::error_code error;
    fs::permissions(file, fs::perms::owner_all, error);
    if (error) return fail("cannot make " + file.string() + " executable: " + error.message());
    return {};
}

fs::path icon_file(const GameShortcutPlaces& places, std::int64_t place_id) {
    return places.icons / ("place-" + std::to_string(place_id) + ".png");
}

bool present(const fs::path& path) {
    std::error_code error;
    return fs::exists(path, error);
}

}

GameShortcutPlaces game_shortcut_places(const AppMenuPlaces& menu, const fs::path& desktop, const fs::path& data_root,
                                        const fs::path& program, const fs::path& appimage) {
    GameShortcutPlaces places;
    places.applications = menu.application_dirs.front();
    places.desktop = desktop;
    places.icons = data_root / "shortcuts";
    places.program = appimage.empty() ? program : appimage;
    if (appimage.empty()) {
        for (const fs::path& dir : menu.application_dirs)
            places.nightcap_entries.push_back(dir / (std::string(kAppId) + ".desktop"));
    }
    return places;
}

fs::path game_shortcut_file(const fs::path& folder, std::int64_t place_id) {
    return folder / (file_prefix() + std::to_string(place_id) + ".desktop");
}

Result<void> add_game_shortcut(const GameShortcutPlaces& places, const fs::path& folder, const ShortcutGame& game) {
    if (folder.empty() || game.place_id <= 0) return fail("Nightcap can't add a shortcut here");
    NIGHTCAP_TRY(command, start_command(places.nightcap_entries, places.program));
    const std::string place = std::to_string(game.place_id);
    NIGHTCAP_TRY(exec, exec_line(command, place));
    std::string icon = kAppId;
    if (!game.icon.empty()) {
        const runtime::TextRead read = runtime::ReadTextFile(game.icon, false, kIconLimit);
        if (read) {
            NIGHTCAP_TRY_VOID(write_file(icon_file(places, game.place_id), read.text));
            icon = string_value(icon_file(places, game.place_id).string());
        }
    }
    return write_shortcut(game_shortcut_file(folder, game.place_id),
                          "[Desktop Entry]\nType=Application\nName=" + string_value(game.name) +
                              "\nComment=Play on Roblox\nIcon=" + icon + "\nExec=" + exec +
                              "\nTerminal=false\nCategories=Game;\n" + std::string(kPlaceKey) + "=" + place + "\n" +
                              std::string(kCommandKey) + "=" + command + "\n");
}

Result<void> remove_game_shortcut(const GameShortcutPlaces& places, const fs::path& folder, std::int64_t place_id) {
    std::error_code error;
    fs::remove(game_shortcut_file(folder, place_id), error);
    if (error) return fail("cannot remove the shortcut: " + error.message());
    // The desktop and the app menu share the icon.
    for (const fs::path& other : {places.applications, places.desktop}) {
        if (!other.empty() && present(game_shortcut_file(other, place_id))) return {};
    }
    fs::remove(icon_file(places, place_id), error);
    return {};
}

Result<void> refresh_game_shortcuts(const GameShortcutPlaces& places) {
    std::vector<fs::path> files;
    for (const fs::path& folder : {places.applications, places.desktop}) {
        if (folder.empty()) continue;
        std::error_code error;
        for (fs::directory_iterator it(folder, error); !error && it != fs::directory_iterator(); it.increment(error)) {
            const std::string name = it->path().filename().string();
            if (name.starts_with(file_prefix()) && name.ends_with(".desktop")) files.push_back(it->path());
        }
    }
    if (files.empty()) return {};
    NIGHTCAP_TRY(command, start_command(places.nightcap_entries, places.program));
    for (const fs::path& file : files) {
        const std::vector<std::string> lines = read_lines(file, kEntryLimit);
        const std::string written(entry_value(lines, kCommandKey));
        const std::string place(entry_value(lines, kPlaceKey));
        if (written.empty() || written == command || place.empty()) continue;
        NIGHTCAP_TRY(before, exec_line(written, place));
        NIGHTCAP_TRY(after, exec_line(command, place));
        std::string text;
        for (const std::string& line : lines) {
            if (line == "Exec=" + before) {
                text += "Exec=" + after + "\n";
            } else if (line.starts_with(std::string(kCommandKey) + "=")) {
                text += std::string(kCommandKey) + "=" + command + "\n";
            } else {
                text += line + "\n";
            }
        }
        NIGHTCAP_TRY_VOID(write_shortcut(file, text));
    }
    return {};
}

}
