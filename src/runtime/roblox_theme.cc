// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/roblox_theme.h"

#define JSON_NOEXCEPTION 1
#include <nlohmann/json.hpp>

#include <string>
#include <system_error>

#include "nightcap/runtime/text_file.h"

namespace nightcap::runtime {
namespace {

constexpr std::size_t kMaximumStorageFile = 64 * 1024 * 1024;

std::optional<GameTheme> ThemeFromStored(std::string_view value) {
    if (value == "light") return GameTheme::kLight;
    if (value == "dark") return GameTheme::kDark;
    if (value == "systemLight" || value == "systemDark") return GameTheme::kSystem;
    return std::nullopt;
}

std::optional<GameTheme> ThemeFromName(std::string_view value) {
    if (value == "light") return GameTheme::kLight;
    if (value == "dark") return GameTheme::kDark;
    if (value == "system") return GameTheme::kSystem;
    return std::nullopt;
}

nlohmann::ordered_json ReadStorage(const std::filesystem::path& file) {
    const TextRead read = ReadTextFile(file, true, kMaximumStorageFile);
    if (!read || read.missing) return {};
    nlohmann::ordered_json storage = nlohmann::ordered_json::parse(read.text, nullptr, false);
    return storage.is_object() ? storage : nlohmann::ordered_json{};
}

std::string UserId(const nlohmann::ordered_json& storage) {
    const auto user = storage.find("UserId");
    if (user == storage.end()) return {};
    if (user->is_string()) return user->get<std::string>();
    if (user->is_number_unsigned()) return std::to_string(user->get<std::uint64_t>());
    return {};
}

nlohmann::ordered_json Choices(const nlohmann::ordered_json& storage) {
    const auto themes = storage.find("DeviceLevelTheme");
    if (themes == storage.end() || !themes->is_string()) return nlohmann::ordered_json::object();
    nlohmann::ordered_json choices =
        nlohmann::ordered_json::parse(themes->get_ref<const std::string&>(), nullptr, false);
    return choices.is_object() ? choices : nlohmann::ordered_json{};
}

Result<void> Replace(const std::filesystem::path& file, std::string_view text) {
    const Result<std::filesystem::path> temporary = WritePrivateTemporary(file, text);
    if (!temporary) return std::unexpected(temporary.error());
    std::error_code error;
    std::filesystem::rename(*temporary, file, error);
    if (!error) return {};
    std::filesystem::remove(*temporary, error);
    return fail("cannot replace " + file.string());
}

}  // namespace

std::string_view GameThemeName(GameTheme theme) {
    switch (theme) {
    case GameTheme::kLight: return "light";
    case GameTheme::kDark: return "dark";
    case GameTheme::kSystem: return "system";
    }
    return "system";
}

std::optional<GameTheme> ReadGameTheme(const std::filesystem::path& app_storage) {
    const nlohmann::ordered_json storage = ReadStorage(app_storage);
    const std::string user = UserId(storage);
    if (user.empty()) return std::nullopt;
    const nlohmann::ordered_json choices = Choices(storage);
    const auto choice = choices.find(user);
    if (choice == choices.end() || !choice->is_string()) return std::nullopt;
    return ThemeFromStored(choice->get_ref<const std::string&>());
}

Result<void> WriteGameTheme(const std::filesystem::path& app_storage, GameTheme theme, bool desktop_dark) {
    nlohmann::ordered_json storage = ReadStorage(app_storage);
    const std::string user = UserId(storage);
    if (user.empty()) return fail("no signed-in account in " + app_storage.string());
    nlohmann::ordered_json choices = Choices(storage);
    if (choices.is_null()) choices = nlohmann::ordered_json::object();
    std::string stored(GameThemeName(theme));
    if (theme == GameTheme::kSystem) stored = desktop_dark ? "systemDark" : "systemLight";
    choices[user] = stored;
    storage["DeviceLevelTheme"] = choices.dump();
    return Replace(app_storage, storage.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

std::optional<ThemeSyncPlan> PlanThemeSync(std::optional<GameTheme> setting, std::optional<GameTheme> game,
                                           std::optional<GameTheme> last_synced) {
    if (!game) {
        if (!setting) return std::nullopt;
        return ThemeSyncPlan{*setting, false, true};
    }
    const bool changed_in_game = !last_synced || game != last_synced;
    if (!setting || changed_in_game) return ThemeSyncPlan{*game, setting != game, false};
    return ThemeSyncPlan{*setting, false, setting != game};
}

std::optional<GameTheme> ReadSyncedTheme(const std::filesystem::path& file) {
    const TextRead read = ReadTextFile(file, true, 64);
    if (!read || read.missing) return std::nullopt;
    std::string_view text = read.text;
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.remove_suffix(1);
    return ThemeFromName(text);
}

Result<void> WriteSyncedTheme(const std::filesystem::path& file, GameTheme theme) {
    return Replace(file, std::string(GameThemeName(theme)) + "\n");
}

}  // namespace nightcap::runtime
