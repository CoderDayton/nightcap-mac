// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/backend.h"

#include "bridge/pages.h"
#include "bridge/value_convert.h"

#include <QCoreApplication>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

#include <unistd.h>

#include <cstdio>
#include <sstream>
#include <string_view>
#include <utility>

#include "nightcap/config/load.h"
#include "nightcap/identity.h"
#include "nightcap/instance/app_cache.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/instance/running_game.h"
#include "nightcap/instance/spawn.h"
#include "nightcap/runtime/build_info.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/settings/sdl_audio_devices.h"
#if NIGHTCAP_UI_HAS_GPUS
#include "nightcap/settings/vulkan_gpus.h"
#endif
#include "nightcap/desktop/app_menu.h"
#include "nightcap/desktop/link_handler.h"
#include "nightcap/settings/update_validator.h"
#include "nightcap/session/server_history.h"
#include "nightcap/update/client.h"

namespace nightcap::ui {

std::string LauncherReopen::Encode() const {
    return card + ' ' + std::to_string(width) + ' ' + std::to_string(height) + ' ' + (maximized ? '1' : '0');
}

std::optional<LauncherReopen> LauncherReopen::Decode(std::string_view text) {
    std::istringstream in{std::string(text)};
    LauncherReopen reopen;
    int maximized = 0;
    if (!(in >> reopen.card >> reopen.width >> reopen.height >> maximized)) return std::nullopt;
    reopen.maximized = maximized != 0;
    return reopen;
}

BackendOptions BackendOptions::FromEnvironment(const runtime::Environment& environment) {
    const runtime::Paths paths = runtime::Paths::FromEnvironment(environment);
    BackendOptions options;
    options.config = {paths.config_file(), paths.config_file_0x(), {settings::UpdatesValidator()}};
    options.fflags = settings::FFlagsFiles::In(paths.config_root());
    options.asset_overlay = paths.asset_overlay_dir();
    options.cache = {
        runtime::RobloxDataRoot(paths), runtime::RobloxTemporaryRoot(paths) / "Roblox",
        runtime::RobloxDataLockPath(paths)};
    options.cache.studio_temporary = runtime::StudioTemporaryRoot(paths) / "Roblox";
    options.cache.studio_lock = paths.state_root() / "studio" / "instance.lock";
    options.config_root = paths.config_root();
    // Through the config loader, which checks the value as it checks every variable.
    const config::LauncherSettings variables = config::LoadText(environment, "").settings.launcher;
    options.accent_override = variables.accent;
    options.font_dir = paths.custom_font_dir();
    options.replacements_dir = paths.replacements_dir();
    options.logs_root = paths.logs_root();
    options.texture_overrides = paths.texture_override_dir();
    options.data_root = paths.data_root();
    options.server_history = session::ServerHistoryFile(paths.state_root());
    options.sign_in_file = paths.cookie_file();
    options.thumbnails = paths.cache_root() / "thumbnails";
    options.home = paths.home();
    options.studio_preferences = runtime::StudioHome(paths) / "Library/Preferences/com.Roblox.RobloxStudio.plist";
    // A Flatpak can't write the host's icon theme.
    if (!environment.HasNonEmpty("FLATPAK_ID")) {
        const std::string data_home = environment.GetOr("XDG_DATA_HOME", "");
        const std::filesystem::path base = !data_home.empty() && std::filesystem::path(data_home).is_absolute()
                                               ? std::filesystem::path(data_home)
                                               : paths.home() / ".local/share";
        options.icon_theme_root = base / "icons/hicolor";
    }
    options.appimage = !desktop::running_appimage(environment).empty();
    const desktop::AppMenuPlaces menu = desktop::app_menu_places(environment, paths);
    if (options.appimage) {
        options.app_menu_entry = menu.entry;
        options.appimage_icon = desktop::appimage_icon(environment);
        options.studio_menu_entry = menu.studio_entry;
        if (!options.appimage_icon.empty()) {
            options.appimage_studio_icon = options.appimage_icon.parent_path() / (std::string(kStudioId) + ".svg");
        }
    }
    // The desktop never reads the Flatpak's own mimeapps.list, only its own once kFlatpakLinksGrant shares it.
    if (environment.HasNonEmpty("FLATPAK_ID")) {
        options.links.install = "flatpak";
        if (const std::filesystem::path shared = desktop::flatpak_shared_link_list(environment, paths.home());
            !shared.empty()) {
            options.links.lookup = {shared};
            options.links.user_file = shared;
            options.links.entries = menu.package_entries;
        }
    } else {
        options.links = {menu.link_defaults, menu.user_link_defaults, menu.application_dirs, {}};
        if (options.appimage) {
            options.links.entries.push_back(menu.entry);
            options.links.install = "appimage";
        }
        options.links.entries.insert(options.links.entries.end(), menu.package_entries.begin(),
                                     menu.package_entries.end());
    }
    options.updater = update::find_updater(environment);
    options.running = instance::InstanceDir::from_environment();
    options.game_program = runtime::FindGameProgram(environment);
    options.studio_entry = desktop::studio_entry_places(menu, options.game_program, options.appimage);
    if (!environment.HasNonEmpty("FLATPAK_ID")) {
        // With desktop icons off, the desktop folder is often the home folder itself.
        std::filesystem::path desktop_dir =
            QStandardPaths::writableLocation(QStandardPaths::DesktopLocation).toStdString();
        std::error_code ignored;
        if (!std::filesystem::is_directory(desktop_dir, ignored) ||
            std::filesystem::equivalent(desktop_dir, paths.home(), ignored)) {
            desktop_dir.clear();
        }
        options.shortcuts = desktop::game_shortcut_places(menu, desktop_dir, options.data_root, options.game_program,
                                                          desktop::running_appimage(environment));
    }
    options.studio_mcp = StudioMcpSetup::Find(environment, options.game_program);
    options.refresh_app_cache = instance::refresh_app_cache;
    const std::string appimage = environment.GetOr("APPIMAGE", "");
    options.restart_program = options.appimage && std::filesystem::path(appimage).is_absolute()
                                  ? std::filesystem::path(appimage)
                                  : options.game_program;
    options.pending_join = runtime::DecodePendingJoin(environment.GetOr(runtime::kPendingJoinVariable, ""));
    options.audio = settings::MakeSdlAudioDeviceSource();
#if NIGHTCAP_UI_HAS_GPUS
    // The launcher lists GPUs by running itself with --list-gpus, so the Vulkan driver stays out of this process.
    std::error_code self_error;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", self_error);
    if (!self_error) options.gpus = settings::MakeVulkanGpuSource(self);
#endif
    options.vrr = MakeVrrSource(QString::fromStdString(environment.GetOr("XDG_CURRENT_DESKTOP", "")),
                                !environment.GetOr("SWAYSOCK", "").empty());
    std::error_code launcher_error;
    options.launcher_program = std::filesystem::read_symlink("/proc/self/exe", launcher_error);
    options.reopened = LauncherReopen::Decode(environment.GetOr(kLauncherReopenVariable, ""));
    return options;
}

Backend::Backend(BackendOptions options, QObject* parent)
    : QObject(parent),
      options_(std::move(options)),
      desktop_(new Desktop(this)),
      config_(new ConfigController(options_.config, this)),
      pages_(BuildPages(*config_, this, !options_.icon_theme_root.empty(), options_.appimage)),
      fflags_(new FFlagsController(options_.fflags, &worker_, this)),
      font_(new FontController(options_.font_dir, &worker_, this)),
      replacements_(new ReplacementsController(options_.replacements_dir, &worker_, this)),
      audio_(new AudioController(config_, &worker_, options_.audio, this)),
      gpus_(new GpuController(config_, &worker_, options_.gpus, this)),
      vrr_(new VrrController(config_, &worker_, options_.vrr, this)),
      storage_(new StorageController(options_.cache, options_.running, &worker_, this)),
      updates_(new UpdatesController(options_.data_root, options_.updater, &network_worker_, this)),
      // Offline backends (tests, ui_shots) never ask GitHub.
      nightcap_updates_(new NightcapUpdatesController(ToQString(runtime::CurrentBuildInfo().version),
                                                      options_.online ? options_.updater : std::nullopt,
                                                      &network_worker_, this)),
      restart_(new RestartController(settings::RunningNightcap(options_.running), &worker_, this)),
      launch_(new LaunchController(options_.game_program, this)),
      studio_(new StudioController(options_.data_root / "studio", options_.cache.studio_lock, options_.updater,
                                   options_.game_program, &network_worker_, this)),
      servers_(
          new ServersController(options_.server_history, options_.config.config_file, launch_, options_.online, this)),
      shortcuts_(new ShortcutsController(options_.shortcuts, options_.refresh_app_cache, this)),
      experiences_(new ExperiencesController(
          {options_.studio_preferences, options_.studio_path_prefixes, options_.home,
           options_.thumbnails.empty() ? options_.thumbnails : options_.thumbnails / "studio",
           options_.config.config_file, options_.data_root / "studio" / "auth" / "roblox.cookies.json"},
          studio_, options_.online, this)),
      search_(new SearchIndex(this, options_.appimage)),
      presence_(new PresencePreview(config_, this)),
      app_(new AppInfo(options_.logs_root, desktop_, &worker_, this)),
      app_icon_(new AppIconController(options_.icon_theme_root, options_.data_root / "app-icon", kAppId,
                                      QStringLiteral("midnight"), this)),
      studio_icon_(new AppIconController(options_.icon_theme_root, options_.data_root / "studio-app-icon", kStudioId,
                                         QStringLiteral("selected"), this)),
      links_(new LinksController(options_.links, this)),
      studio_links_(new LinksController(options_.links, this, desktop::LinkKind::kStudio)),
      place_files_(new LinksController(PlaceFilePlaces(options_.links), this, desktop::LinkKind::kPlaceFiles)),
      studio_menu_(new StudioMenuController(options_.studio_entry, options_.refresh_app_cache, this)),
      studio_mcp_(new StudioMcpController(options_.studio_mcp, this)),
      launch_options_(new LaunchOptionsController(this)),
      theme_(new ThemeController(config_, QString::fromStdString(options_.accent_override),
                                 options_.data_root / "themes", this)),
      background_(new BackgroundController(config_, this)),
      pending_join_(options_.pending_join) {
    app_icon_->KeepDefaultFor(options_.app_menu_entry, options_.appimage_icon);
    studio_icon_->KeepDefaultFor(options_.studio_menu_entry, options_.appimage_studio_icon);
    servers_->set_thumbnail_dir(options_.thumbnails);
    servers_->set_sign_in_file(options_.sign_in_file);
    // What the Servers page's join field checks, asked again once a share link resolves.
    servers_->set_can_join([this] {
        return launch_->available() && !launch_->starting() && !updates_->downloading() && !updates_->notInstalled();
    });
    connect(config_, &ConfigController::actionRequested, this, &Backend::OnAction);
    connect(config_, &ConfigController::statusChanged, this,
            [this] { SetStatus(config_->status(), config_->canUndo() && !config_->status().isEmpty()); });
    connect(config_, &ConfigController::saved, this,
            [this](const QStringList&, bool needs_restart) { restart_->NoteChange(needs_restart); });
    const auto applied = [this](const QString& status) {
        SetStatus(status, false);
        restart_->NoteChange(true);
    };
    connect(fflags_, &FFlagsController::saved, this, applied);
    connect(font_, &FontController::applied, this, applied);
    connect(replacements_, &ReplacementsController::applied, this, applied);
    connect(desktop_, &Desktop::failed, this, &Backend::say);
    connect(shortcuts_, &ShortcutsController::said, this, &Backend::say);
    DesktopBlur::OnAvailabilityChange(this, [this] { RecheckBlur(); });
    connect(app_icon_, &AppIconController::applied, this, &Backend::say);
    connect(studio_icon_, &AppIconController::applied, this, &Backend::say);
    // The game can take a while to answer (it may update the client first):
    // look every 2 s until it shows up, so Play can't start a second copy.
    auto* watch = new QTimer(this);
    watch->setInterval(2000);
    connect(watch, &QTimer::timeout, restart_, &RestartController::probe);
    connect(launch_, &LaunchController::launched, watch, qOverload<>(&QTimer::start));
    connect(restart_, &RestartController::changed, this, [this] {
        if (restart_->running()) launch_->Shown();
    });
    connect(launch_, &LaunchController::shown, this, &Backend::OnGameShown);
    game_end_watch_ = new QTimer(this);
    game_end_watch_->setInterval(instance::kGameEndPoll);
    connect(game_end_watch_, &QTimer::timeout, this, &Backend::CheckGameEnd);
    connect(config_, &ConfigController::saved, servers_, &ServersController::load);
    connect(launch_, &LaunchController::changed, this, [this, watch] {
        if (!launch_->starting()) watch->stop();
    });
    if (options_.watch_files) {
        watch_ = new FileWatch(
            {options_.config.config_file, options_.fflags.fflags, options_.fflags.presets, options_.server_history},
            this);
        connect(watch_, &FileWatch::changed, this, &Backend::activate);
        // The updater, the game or another launcher can change what is installed.
        installed_watch_ =
            new FileWatch({options_.data_root / "current.json", options_.data_root / "update.json"}, this);
        connect(installed_watch_, &FileWatch::changed, this, [this] {
            updates_->load();
            if (!updates_->downloading()) updates_->Assess(false);
        });
        // The folder itself too, so a Studio installed after the launcher opened is seen.
        auto* studio_watch =
            new FileWatch({options_.data_root / "studio", options_.data_root / "studio" / "current.json"}, this);
        connect(studio_watch, &FileWatch::changed, this, [this] {
            studio_->updates()->load();
            if (!studio_->updates()->downloading()) studio_->updates()->Assess(false);
        });
    }
    if (QFile saved(QString::fromStdString((options_.data_root / "launcher-side").string()));
        saved.open(QIODevice::ReadOnly) && saved.readAll().trimmed() == "studio") {
        side_ = QStringLiteral("studio");
    }
    connect(updates_, &UpdatesController::assessed, this, [this] {
        JoinIfReady();
        AutoUpdate();
    });
    connect(updates_, &UpdatesController::downloadFailed, this, &Backend::AutoUpdate);
    connect(studio_->updates(), &UpdatesController::assessed, this, &Backend::AutoUpdate);
    connect(studio_->updates(), &UpdatesController::downloadFailed, this, &Backend::AutoUpdate);
    connect(studio_, &StudioController::closed, this, [this] {
        studio_->updates()->NoteClosed();
        studio_->updates()->Assess(options_.online);
    });
    connect(studio_, &StudioController::changed, this, [this] {
        if (waiting_for_studio_ && !studio_->running() && !studio_->starting()) AutoUpdate();
    });
    connect(nightcap_updates_, &NightcapUpdatesController::answered, this, &Backend::AutoUpdate);
    connect(nightcap_updates_, &NightcapUpdatesController::installed, this, &Backend::AutoUpdate);
    // Nothing else probes the game once it is up, so its exit would go unseen.
    game_watch_ = new QTimer(this);
    game_watch_->setInterval(10000);
    connect(game_watch_, &QTimer::timeout, restart_, &RestartController::probe);
    const auto game_closed = [this] {
        if (waiting_for_game_ && !restart_->running() && !launch_->starting()) AutoUpdate();
    };
    connect(restart_, &RestartController::changed, this, game_closed);
    connect(launch_, &LaunchController::changed, this, game_closed);
    connect(launch_, &LaunchController::changed, this, [this] {
        if (!launch_->starting()) JoinIfReady();
    });
}

Backend::~Backend() = default;

bool Backend::scenes() const {
#if NIGHTCAP_UI_SCENES
    return true;
#else
    return false;
#endif
}

QVariantMap Backend::reopened() const {
    if (!options_.reopened) return {};
    return {
        {QStringLiteral("card"), ToQString(options_.reopened->card)},
        {QStringLiteral("width"), options_.reopened->width},
        {QStringLiteral("height"), options_.reopened->height},
        {QStringLiteral("maximized"), options_.reopened->maximized}};
}

void Backend::reopen(const QString& card, int width, int height, bool maximized) {
    if (options_.reopened) return;
    reopen_request_ = LauncherReopen{card.toStdString(), width, height, maximized};
    emit reopenRequested();
}

void Backend::start() {
    restart_->probe();
    fflags_->load();
    updates_->load();
    studio_->updates()->load();
    studio_->probe();
    // Every launcher start asks Roblox and GitHub; the toggles only decide whether an update installs by itself.
    if (options_.online) updates_->Assess(true);
    // Without Studio there is nothing to compare, so Roblox isn't asked.
    std::error_code ignored;
    if (options_.online && std::filesystem::exists(options_.data_root / "studio" / "current.json", ignored)) {
        studio_->updates()->Assess(true);
    }
    nightcap_updates_->load();
    servers_->load();
    shortcuts_->refresh();
}

bool Backend::StoredBool(const char* key) const {
    const settings::ConfigEditor* editor = config_->editor();
    const settings::Setting* setting = settings::FindSetting(key);
    if (editor == nullptr || setting == nullptr) return false;
    const settings::Value value = settings::EffectiveValue(*setting, editor->Stored(key));
    const auto* flag = std::get_if<bool>(&value);
    return flag != nullptr && *flag;
}

// Only an AppImage replaces itself without a password prompt. Runs once per launcher start.
bool Backend::TryInstallNightcap() {
    if (nightcap_tried_ || !StoredBool("updates.nightcap_automatic") || !nightcap_updates_->newer() ||
        !nightcap_updates_->canInstall() || nightcap_updates_->kind() != QStringLiteral("appimage")) {
        return false;
    }
    nightcap_tried_ = true;
    nightcap_updates_->install();
    return true;
}

bool Backend::TryUpdateStudio() {
    // Cleared first: the probe can report Studio closed and come back here.
    waiting_for_studio_ = false;
    if (!studio_->updates()->behind() || !StoredBool("updates.automatic")) return false;
    studio_->probe();
    if (studio_->updates()->downloading()) return true;
    waiting_for_studio_ = studio_->running() || studio_->starting();
    return !waiting_for_studio_ && studio_->updates()->TryAutomatic();
}

void Backend::AutoUpdate() {
    if (updates_->downloading() || nightcap_updates_->installing()) return;
    // Nothing installs under a running game, nor one on its way up.
    waiting_for_game_ = restart_->running() || launch_->starting();
    if (waiting_for_game_) {
        game_watch_->start();
        return;
    }
    game_watch_->stop();
    // behind() leaves out a missing Roblox: the first install always waits for Download.
    // Its test launches open the game, so on Studio's side it waits for the Player's, unless a join needs it now.
    const bool player_wanted = side_ == QLatin1String("player") || !pending_join_.empty();
    if (player_wanted && StoredBool("updates.automatic") && updates_->TryAutomatic()) return;
    // Studio's download is long, so it never holds up the Player's; Nightcap's own update waits for both.
    if (studio_->updates()->downloading() || TryUpdateStudio()) return;
    (void)TryInstallNightcap();
}

void Backend::SetPendingJoin(std::vector<std::string> arguments) {
    if (arguments.empty()) return;
    pending_join_ = std::move(arguments);
    emit joinChanged();
    // The game decided Roblox was too old; ask again before joining or downloading.
    updates_->Assess(options_.online);
}

void Backend::JoinIfReady() {
    if (pending_join_.empty() || updates_->downloading() || updates_->required() || updates_->state().isEmpty()) {
        return;
    }
    joinNow();
}

void Backend::setSide(const QString& side) {
    if (side == side_ || (side != QLatin1String("player") && side != QLatin1String("studio"))) return;
    side_ = side;
    emit sideChanged();
    std::error_code ignored;
    std::filesystem::create_directories(options_.data_root, ignored);
    QSaveFile file(QString::fromStdString((options_.data_root / "launcher-side").string()));
    if (!file.open(QIODevice::WriteOnly) || file.write(side.toUtf8()) != side.size() || !file.commit())
        std::fprintf(stderr, "[launcher] cannot save the launcher side\n");
    if (side_ == QLatin1String("player")) AutoUpdate();
}

void Backend::joinNow() {
    // A start on its way up would refuse it; the join runs once that start settles.
    if (pending_join_.empty() || launch_->starting()) return;
    launch_->Join(std::exchange(pending_join_, {}));
    emit joinChanged();
}

void Backend::activate() {
    config_->refresh();
    fflags_->OnFilesChanged();
    restart_->probe();
    studio_->probe();
    servers_->load();
    links_->Recheck();
    studio_links_->Recheck();
    place_files_->Recheck();
    RecheckBlur();
}

void Backend::RecheckBlur() {
    if (const bool blur = blur_check_(); blur != desktop_blur_) {
        desktop_blur_ = blur;
        emit desktopBlurChanged();
    }
}

void Backend::OnGameShown() {
    QString action = Stored("launcher.after_play");
    raise_on_game_end_ = false;
    // Closing would stop Studio's download, so the window would stay to ask about it.
    if (action == QLatin1String("close") && studio_->updates()->downloading()) action = QStringLiteral("minimize");
    if (action != QLatin1String("keep") && StoredBool("launcher.reopen_after_game") && options_.running) {
        // Without a launcher left waiting, a minimized one is still the way back.
        if (action == QLatin1String("close") && !LeaveLauncherWaiting()) action = QStringLiteral("minimize");
        raise_on_game_end_ = action == QLatin1String("minimize");
    }
    // Watched whatever after_play says, so the status shows the game closed within a few polls.
    if (options_.running) {
        game_end_quiet_ = 0;
        game_end_watch_->start();
    }
    emit gameShown(action);
}

// Only the lock is read, so the game itself never hears from the launcher.
void Backend::CheckGameEnd() {
    const Result<bool> held = instance::lock_held(options_.running->lock_path());
    game_end_quiet_ = !held || !*held ? game_end_quiet_ + 1 : 0;
    if (game_end_quiet_ < instance::kGameEndQuietPolls) return;
    game_end_watch_->stop();
    restart_->probe();
    updates_->NoteClosed();
    updates_->Assess(options_.online);
    nightcap_updates_->Refresh();
    if (std::exchange(raise_on_game_end_, false)) emit gameEnded();
}

bool Backend::LeaveLauncherWaiting() {
    if (options_.launcher_program.empty()) return false;
    instance::LaunchCommand command{
        options_.launcher_program, {options_.launcher_program.string(), "--after-game"}, {}, {}};
    const std::string_view dir_variable = instance::kInstanceDirVariable;
    for (char* const* entry = environ; *entry != nullptr; ++entry) {
        const std::string_view text = *entry;
        if (!(text.starts_with(dir_variable) && text.size() > dir_variable.size() &&
              text[dir_variable.size()] == '=')) {
            command.environment.emplace_back(text);
        }
    }
    command.environment.push_back(std::string(dir_variable) + "=" + options_.running->path().string());
    if (const Result<void> started = instance::spawn_detached(command); !started) {
        std::fprintf(stderr, "[launcher] can't wait for the game to close: %s\n", started.error().message.c_str());
        return false;
    }
    return true;
}

void Backend::set_game_end_poll(std::chrono::milliseconds poll) { game_end_watch_->setInterval(poll); }

QString Backend::Stored(const char* key) const {
    const settings::ConfigEditor* editor = config_->editor();
    const settings::Setting* setting = settings::FindSetting(key);
    if (editor == nullptr || setting == nullptr) return {};
    const settings::Value value = settings::EffectiveValue(*setting, editor->Stored(key));
    const auto* text = std::get_if<std::string>(&value);
    return text != nullptr ? ToQString(*text) : QString();
}

void Backend::say(const QString& status) { SetStatus(status, false); }

void Backend::clearStatus() { SetStatus(QString(), false); }

void Backend::SetStatus(const QString& status, bool undo) {
    status_ = status;
    status_undo_ = undo;
    ++status_serial_;
    emit statusChanged();
}

void Backend::OnAction(const QString& key) {
    const settings::Setting* setting = settings::FindSetting(key.toStdString());
    if (setting == nullptr) return;
    switch (setting->action) {
    case settings::Action::kOpenConfigFolder: desktop_->openFolder(ToQString(options_.config_root)); break;
    case settings::Action::kOpenAssetFolder: desktop_->openFolder(ToQString(options_.asset_overlay)); break;
    case settings::Action::kOpenTexturesFolder: desktop_->openFolder(ToQString(options_.texture_overrides)); break;
    case settings::Action::kClearCache: emit clearCacheRequested(); break;
    case settings::Action::kPickFont:
    case settings::Action::kNone: break;
    }
}

}
