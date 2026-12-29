// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/studio_entry.h"

#include <algorithm>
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

constexpr std::string_view kGroup = "[Desktop Entry]";
constexpr std::size_t kLimit = 64 * 1024;

bool is_key(std::string_view line, std::string_view key) {
    const std::size_t equals = line.find('=');
    return equals != std::string_view::npos && trim(line.substr(0, equals)) == key;
}

bool present(const fs::path& path) {
    std::error_code error;
    return !path.empty() && fs::exists(path, error);
}

bool packaged(const StudioEntryPlaces& places) { return std::ranges::any_of(places.package_entries, present); }

// An icon named by its path has Studio's beside it.
std::string icon(const StudioEntryPlaces& places) {
    const fs::path player(entry_value(read_lines(places.player_entry, kLimit), "Icon"));
    if (player.is_absolute()) {
        const fs::path studio = player.parent_path() / (std::string(kStudioId) + player.extension().string());
        if (present(studio)) return studio.string();
    }
    return kStudioId;
}

Result<std::string> new_entry(const StudioEntryPlaces& places) {
    NIGHTCAP_TRY(command, start_command({places.player_entry}, places.program));
    return std::string(kGroup) + "\nType=Application\nName=" + kStudioName + "\nGenericName=" + kStudioGenericName +
           "\nComment=" + kStudioComment + "\nIcon=" + icon(places) + "\nExec=" + command +
           " --studio %f\nTerminal=false\nCategories=Development;\nMimeType=" + kPlaceType +
           ";\nStartupWMClass=" + kStudioId +
           "\nActions=launcher;settings;\n\n[Desktop Action launcher]\nName=Open Launcher\nExec=" + command +
           " --launcher\n\n[Desktop Action settings]\nName=Settings\nExec=" + command + " --settings\n";
}

}

std::string_view entry_value(const std::vector<std::string>& lines, std::string_view key) {
    bool inside = false;
    for (const std::string& raw : lines) {
        const std::string_view line = trim(raw);
        if (line.starts_with('[')) {
            inside = line == kGroup;
        } else if (inside && is_key(line, key)) {
            return trim(line.substr(line.find('=') + 1));
        }
    }
    return {};
}

Result<std::string> start_command(const std::vector<fs::path>& entries, const fs::path& program) {
    for (const fs::path& entry : entries) {
        const std::vector<std::string> lines = read_lines(entry, kLimit);
        std::string_view command = entry_value(lines, "Exec");
        for (const std::string_view field : {" %u", " %U"}) {
            if (command.ends_with(field)) command.remove_suffix(field.size());
        }
        if (!command.empty()) return std::string(trim(command));
    }
    return exec_argument(program);
}

bool entry_hidden(const std::vector<std::string>& lines) { return entry_value(lines, "Hidden") == "true"; }

std::string with_hidden(const std::vector<std::string>& lines, bool hidden) {
    std::string text;
    bool inside = false;
    for (const std::string& raw : lines) {
        const std::string_view line = trim(raw);
        if (line.starts_with('[')) inside = line == kGroup;
        if (inside && is_key(line, "Hidden")) continue;
        text += raw + "\n";
        if (hidden && line == kGroup) text += "Hidden=true\n";
    }
    return text;
}

StudioEntryPlaces studio_entry_places(const AppMenuPlaces& menu, const fs::path& program, bool appimage) {
    StudioEntryPlaces places;
    if (appimage) {
        places.entry = menu.studio_entry;
        return places;
    }
    const std::string name = std::string(kStudioId) + ".desktop";
    // The user's folder comes first, then the ones packages install to.
    places.entry = menu.application_dirs.front() / name;
    places.player_entry = menu.application_dirs.front() / (std::string(kAppId) + ".desktop");
    for (std::size_t i = 1; i < menu.application_dirs.size(); ++i)
        places.package_entries.push_back(menu.application_dirs[i] / name);
    places.program = program;
    const std::string types = std::string(kStudioId) + ".xml";
    places.types = menu.studio_types.parent_path() / types;
    places.types_source = program.parent_path().parent_path() / "share/mime/packages" / types;
    return places;
}

bool studio_entry_shown(const StudioEntryPlaces& places) {
    const std::vector<std::string> lines = read_lines(places.entry, kLimit);
    return lines.empty() ? packaged(places) : !entry_hidden(lines);
}

Result<void> show_studio_entry(const StudioEntryPlaces& places, bool shown) {
    if (studio_entry_shown(places) == shown) return {};
    const std::vector<std::string> lines = read_lines(places.entry, kLimit);
    if (!lines.empty()) return write_file(places.entry, with_hidden(lines, !shown));
    if (places.program.empty()) return fail("Nightcap has no app menu entry for Studio here");
    NIGHTCAP_TRY(text, new_entry(places));
    if (!shown) return write_file(places.entry, with_hidden(split(trim(text), '\n'), true));
    if (present(places.types_source)) {
        const runtime::TextRead types = runtime::ReadTextFile(places.types_source, false, kLimit);
        if (!types) return fail("cannot read " + places.types_source.string() + ": " + types.error);
        NIGHTCAP_TRY_VOID(write_file(places.types, types.text));
    }
    return write_file(places.entry, text);
}

}
