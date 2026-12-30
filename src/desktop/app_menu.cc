// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/app_menu.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <system_error>

#include "hidden_entry.h"
#include "link_defaults.h"
#include "nightcap/desktop/link_handler.h"
#include "nightcap/platform/application.h"
#include "nightcap/runtime/text_file.h"
#include "text_lines.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kTargetKey = "X-Nightcap-AppImage=";
constexpr std::size_t kEntryLimit = 64 * 1024;

fs::path absolute_variable(const runtime::Environment& environment, std::string_view name) {
    const fs::path value = environment.GetOr(name, "");
    return value.is_absolute() ? value : fs::path{};
}

fs::path data_home(const runtime::Environment& environment, const runtime::Paths& paths) {
    const fs::path configured = absolute_variable(environment, "XDG_DATA_HOME");
    return configured.empty() ? paths.home() / ".local/share" : configured;
}

bool present(const fs::path& path) {
    std::error_code error;
    return !path.empty() && fs::exists(path, error);
}

bool inside(const fs::path& path, const fs::path& root) {
    const fs::path relative = path.lexically_normal().lexically_relative(root.lexically_normal());
    return !relative.empty() && *relative.begin() != "..";
}

// Only the entry this module wrote names its AppImage.
fs::path target_of(const fs::path& entry) {
    const std::vector<std::string> lines = read_lines(entry, kEntryLimit);
    const auto line = std::ranges::find_if(lines, [](const std::string& l) { return l.starts_with(kTargetKey); });
    return line == lines.end() ? fs::path{} : fs::path(line->substr(kTargetKey.size()));
}

Result<void> remove_file(const fs::path& path) {
    std::error_code error;
    fs::remove(path, error);
    if (error) return fail("cannot remove " + path.string() + ": " + error.message());
    return {};
}

// GTK trusts an icon cache only while it is newer than the theme folder.
void touch_theme(const fs::path& icon) {
    const fs::path theme = icon.parent_path().parent_path().parent_path();
    std::error_code ignored;
    if (fs::exists(theme, ignored)) fs::last_write_time(theme, fs::file_time_type::clock::now(), ignored);
}

Result<void> remove_entry(const AppMenuPlaces& places) {
    NIGHTCAP_TRY_VOID(remove_file(places.entry));
    NIGHTCAP_TRY_VOID(release_roblox_links(places.user_link_defaults, kAppMenuEntryName));
    // With an App icon chosen in Settings, the icon is Settings' to keep.
    if (!present(places.icon_choice)) {
        NIGHTCAP_TRY_VOID(remove_file(places.icon));
        touch_theme(places.icon);
    }
    if (places.studio_entry.empty()) return {};
    NIGHTCAP_TRY_VOID(remove_file(places.studio_entry));
    NIGHTCAP_TRY_VOID(release_roblox_links(places.user_link_defaults, kStudioMenuEntryName));
    if (!places.studio_types.empty()) NIGHTCAP_TRY_VOID(remove_file(places.studio_types));
    if (!present(places.studio_icon_choice)) {
        NIGHTCAP_TRY_VOID(remove_file(places.studio_icon));
        touch_theme(places.studio_icon);
    }
    return {};
}

Result<void> copy_icon(const fs::path& source, const fs::path& icon) {
    if (present(icon) || source.empty()) return {};
    const runtime::TextRead read = runtime::ReadTextFile(source, false, 4 * 1024 * 1024);
    if (!read) return fail("cannot read the AppImage's icon " + source.string() + ": " + read.error);
    NIGHTCAP_TRY_VOID(write_file(icon, read.text));
    touch_theme(icon);
    return {};
}

// True when the file changed.
Result<bool> copy_types(const fs::path& source, const fs::path& types) {
    if (types.empty() || !present(source)) return false;
    const runtime::TextRead read = runtime::ReadTextFile(source, false, kEntryLimit);
    if (!read) return fail("cannot read the AppImage's file types " + source.string() + ": " + read.error);
    const runtime::TextRead current = runtime::ReadTextFile(types, true, kEntryLimit);
    if (current && !current.missing && current.text == read.text) return false;
    NIGHTCAP_TRY_VOID(write_file(types, read.text));
    return true;
}

}

AppMenuPlaces app_menu_places(const runtime::Environment& environment, const runtime::Paths& paths) {
    const std::string id = platform::kApplicationId;
    const fs::path home = data_home(environment, paths);
    AppMenuPlaces places;
    places.entry = home / "applications" / kAppMenuEntryName;
    places.icon = home / "icons/hicolor/scalable/apps" / (id + ".svg");
    places.icon_choice = paths.data_root() / "app-icon";
    places.asked = paths.state_root() / "app-menu-asked";
    places.studio_entry = home / "applications" / kStudioMenuEntryName;
    places.studio_icon = home / "icons/hicolor/scalable/apps" / (std::string(kStudioId) + ".svg");
    places.studio_icon_choice = paths.data_root() / "studio-app-icon";
    places.studio_types = home / "mime/packages" / (std::string(kStudioId) + ".appimage.xml");
    places.package_entries.push_back(home / "applications" / (id + ".desktop"));
    places.application_dirs.push_back(home / "applications");
    // The AppImage puts its own folders on the XDG lists; those aren't installed.
    const fs::path app_dir = absolute_variable(environment, "APPDIR");
    const auto dirs_of = [&](std::string_view variable, std::string_view fallback) {
        std::string listed = environment.GetOr(variable, "");
        std::vector<fs::path> dirs;
        for (const std::string& dir : split(listed.empty() ? fallback : listed, ':')) {
            const fs::path path(dir);
            if (path.is_absolute() && (app_dir.empty() || !inside(path, app_dir))) dirs.push_back(path);
        }
        return dirs;
    };
    const std::vector<fs::path> data_dirs = dirs_of("XDG_DATA_DIRS", "/usr/local/share:/usr/share");
    for (const fs::path& dir : data_dirs) {
        places.package_entries.push_back(dir / "applications" / (id + ".desktop"));
        places.application_dirs.push_back(dir / "applications");
    }

    std::vector<std::string> desktops;
    for (std::string desktop : split(environment.GetOr("XDG_CURRENT_DESKTOP", ""), ':')) {
        if (desktop.empty()) continue;
        std::ranges::transform(desktop, desktop.begin(), [](unsigned char c) { return std::tolower(c); });
        desktops.push_back(std::move(desktop));
    }
    const auto add_lists = [&](const fs::path& dir) {
        for (const std::string& desktop : desktops) places.link_defaults.push_back(dir / (desktop + "-mimeapps.list"));
        places.link_defaults.push_back(dir / "mimeapps.list");
    };
    const fs::path configured = absolute_variable(environment, "XDG_CONFIG_HOME");
    const fs::path config_home = configured.empty() ? paths.home() / ".config" : configured;
    places.user_link_defaults = config_home / "mimeapps.list";
    add_lists(config_home);
    for (const fs::path& dir : dirs_of("XDG_CONFIG_DIRS", "/etc/xdg")) add_lists(dir);
    add_lists(home / "applications");
    for (const fs::path& dir : data_dirs) add_lists(dir / "applications");
    return places;
}

fs::path running_appimage(const runtime::Environment& environment) {
    const fs::path appimage = absolute_variable(environment, "APPIMAGE");
    std::error_code error;
    return !appimage.empty() && fs::is_regular_file(appimage, error) ? appimage : fs::path{};
}

fs::path appimage_icon(const runtime::Environment& environment) {
    const fs::path app_dir = absolute_variable(environment, "APPDIR");
    if (app_dir.empty()) return {};
    const std::string name = std::string(platform::kApplicationId) + ".svg";
    // quick-sharun copies the ICON it is given to both of these.
    for (const fs::path& candidate : {app_dir / name, app_dir / ".DirIcon"}) {
        std::error_code error;
        if (!fs::is_regular_file(candidate, error)) continue;
        const runtime::TextRead head = runtime::ReadTextFile(candidate, false, 4 * 1024 * 1024);
        if (head && trim(head.text).starts_with('<')) return candidate;
    }
    return {};
}

// Exec quoting from the Desktop Entry spec: the argument is double-quoted with
// " ` $ \ escaped, then every backslash is doubled again as a string value.
Result<std::string> exec_argument(const fs::path& program) {
    std::string quoted = "\"";
    for (const char c : program.string()) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) {
            return fail("a desktop entry can't name a program whose path holds control characters: " +
                        program.string());
        }
        if (c == '"' || c == '`' || c == '$') quoted += "\\\\";
        if (c == '\\') quoted += "\\\\\\";
        if (c == '%') quoted += '%';
        quoted += c;
    }
    return quoted + "\"";
}

Result<std::string> app_menu_entry(const fs::path& appimage, bool studio) {
    const std::string path = appimage.string();
    NIGHTCAP_TRY(exec, exec_argument(appimage));
    std::string tryexec;
    for (const char c : path) tryexec += c == '\\' ? std::string("\\\\") : std::string(1, c);
    const std::string id = studio ? kStudioId : platform::kApplicationId;
    const std::string head = studio ? std::string("Name=") + kStudioName + "\nGenericName=" + kStudioGenericName +
                                          "\nComment=" + kStudioComment + "\n"
                                    : std::string("Name=") + kAppName + "\nGenericName=" + kAppGenericName +
                                          "\nComment=" + kAppComment + "\n";
    const std::string start = studio ? "Exec=" + exec + " --studio %f\nTerminal=false\nCategories=Development;\n" +
                                           "MimeType=" + kPlaceType + ";\n"
                                     : "Exec=" + exec +
                                           " %u\nTerminal=false\nCategories=Game;\n"
                                           "MimeType=x-scheme-handler/roblox-player;x-scheme-handler/roblox;"
                                           "x-scheme-handler/roblox-studio-auth;x-scheme-handler/roblox-studio;\n";
    return "[Desktop Entry]\n"
           "Type=Application\n" +
           head + "Icon=" + id + "\nTryExec=" + tryexec + "\n" + start + "StartupWMClass=" + id +
           "\n"
           "Actions=launcher;settings;\n" +
           std::string(kTargetKey) + path +
           "\n"
           "\n"
           "[Desktop Action launcher]\n"
           "Name=Open Launcher\n"
           "Exec=" +
           exec +
           " --launcher\n"
           "\n"
           "[Desktop Action settings]\n"
           "Name=Settings\n"
           "Exec=" +
           exec + " --settings\n";
}

bool should_ask_for_app_menu(const AppMenuPlaces& places, const fs::path& appimage, bool wanted) {
    if (appimage.empty() || wanted || present(places.asked)) return false;
    for (const fs::path& entry : places.package_entries) {
        if (present(entry)) return false;
    }
    return true;
}

Result<void> note_app_menu_asked(const AppMenuPlaces& places) { return write_file(places.asked, "asked\n"); }

Result<AppMenuUpdate> update_app_menu(const AppMenuPlaces& places, const fs::path& appimage,
                                      const fs::path& icon_source, bool wanted) {
    AppMenuUpdate update;
    // Studio's entry alone, its Player entry deleted by hand, still names the AppImage to clean up after.
    fs::path target = target_of(places.entry);
    if (target.empty() && !places.studio_entry.empty()) target = target_of(places.studio_entry);
    const bool ours = !target.empty();
    const bool packaged = std::ranges::any_of(places.package_entries, present);
    // A package's own entry makes this one a duplicate. Outside an AppImage the
    // setting isn't applied; only an entry whose AppImage is gone goes.
    const bool remove = ours && (packaged || (appimage.empty() ? !present(target) : !wanted));
    if (remove) {
        NIGHTCAP_TRY_VOID(remove_entry(places));
        update.change = AppMenuChange::kRemoved;
        return update;
    }
    if (appimage.empty() || !wanted || packaged) return update;
    const auto write_entry = [&](const fs::path& entry, const fs::path& source, const fs::path& icon,
                                 bool studio) -> Result<bool> {
        NIGHTCAP_TRY(contents, app_menu_entry(appimage, studio));
        if (studio && entry_hidden(read_lines(entry, kEntryLimit)))
            contents = with_hidden(split(trim(contents), '\n'), true);
        if (const auto copied = copy_icon(source, icon); !copied) update.warnings.push_back(copied.error().message);
        const runtime::TextRead current = runtime::ReadTextFile(entry, true, kEntryLimit);
        if (current && !current.missing && current.text == contents) return false;
        NIGHTCAP_TRY_VOID(write_file(entry, contents));
        return true;
    };
    NIGHTCAP_TRY(wrote, write_entry(places.entry, icon_source, places.icon, false));
    if (!places.studio_entry.empty()) {
        const fs::path studio_source =
            icon_source.empty() ? fs::path() : icon_source.parent_path() / (std::string(kStudioId) + ".svg");
        NIGHTCAP_TRY(wrote_studio, write_entry(places.studio_entry, studio_source, places.studio_icon, true));
        wrote = wrote || wrote_studio;
        const auto types = copy_types(
            icon_source.parent_path() / "share/mime/packages" / (std::string(kStudioId) + ".xml"), places.studio_types);
        if (!types) update.warnings.push_back(types.error().message);
        wrote = wrote || (types && *types);
    }
    if (wrote) update.change = ours ? AppMenuChange::kUpdated : AppMenuChange::kAdded;
    const auto took = take_roblox_links(places.link_defaults, places.user_link_defaults, kAppMenuEntryName);
    if (took) {
        update.took_links = *took;
    } else {
        update.warnings.push_back("cannot make it open Roblox links: " + took.error().message);
    }
    return update;
}

Result<DesktopSetupResult> set_up_desktop(const AppMenuPlaces& places, const fs::path& appimage,
                                          const fs::path& icon_source, DesktopSetup what,
                                          const std::function<bool()>& save_app_menu_setting) {
    DesktopSetupResult result;
    const auto package = std::ranges::find_if(places.package_entries, present);
    const bool packaged = package != places.package_entries.end();
    if (!packaged && !appimage.empty() && (what.app_menu || what.roblox_links)) {
        if (!save_app_menu_setting()) return fail("cannot save runtime.app_menu_entry");
        if (auto noted = note_app_menu_asked(places); !noted) result.warnings.push_back(noted.error().message);
        NIGHTCAP_TRY(updated, update_app_menu(places, appimage, icon_source, true));
        result.change = updated.change;
        result.warnings.insert(result.warnings.end(), updated.warnings.begin(), updated.warnings.end());
    }
    const fs::path entry = packaged ? *package : appimage.empty() ? fs::path() : places.entry;
    if (entry.empty() || !present(entry)) {
        return fail("Nightcap has no app menu entry here; only the AppImage adds its own");
    }
    if (!what.roblox_links) return result;
    const std::string name = entry.filename().string();
    NIGHTCAP_TRY_VOID(set_roblox_link_default(places.user_link_defaults, name));
    // A list read before the user's own, such as <desktop>-mimeapps.list, still decides.
    for (const fs::path& list : places.link_defaults) {
        if (list == places.user_link_defaults) break;
        const RobloxLinkDefaults named = roblox_link_defaults({list}, places.application_dirs);
        const auto other = [&](const std::string& app) { return !app.empty() && app != name; };
        if (other(named.player) || other(named.deeplink)) {
            return fail(list.string() + " picks another app for Roblox links first");
        }
    }
    return result;
}

}
