// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "bridge/vrr_controller.h"
#include "bridge/app_icon_controller.h"
#include "bridge/app_info.h"
#include "bridge/background_controller.h"
#include "bridge/audio_controller.h"
#include "bridge/desktop_blur.h"
#include "bridge/gpu_controller.h"
#include "bridge/config_controller.h"
#include "bridge/desktop.h"
#include "bridge/fflags/controller.h"
#include "bridge/file_watch.h"
#include "bridge/replacements_controller.h"
#include "bridge/font_controller.h"
#include "bridge/launch_controller.h"
#include "bridge/launch_options_controller.h"
#include "bridge/links_controller.h"
#include "bridge/nightcap_updates_controller.h"
#include "bridge/presence_preview.h"
#include "bridge/record_list.h"
#include "bridge/restart_controller.h"
#include "bridge/search_index.h"
#include "bridge/experiences_controller.h"
#include "bridge/servers_controller.h"
#include "bridge/shortcuts_controller.h"
#include "bridge/theme_controller.h"
#include "bridge/storage_controller.h"
#include "bridge/studio_controller.h"
#include "bridge/studio_mcp_controller.h"
#include "bridge/studio_menu_controller.h"
#include "bridge/updates_controller.h"
#include "bridge/worker.h"
#include "nightcap/runtime/env.h"

namespace nightcap::ui {

// The window as it was when the launcher reopened itself to change renderer, so the new one opens the same way.
struct LauncherReopen {
    std::string card;
    int width = 0;
    int height = 0;
    bool maximized = false;

    std::string Encode() const;
    static std::optional<LauncherReopen> Decode(std::string_view text);
};
inline constexpr char kLauncherReopenVariable[] = "NIGHTCAP_LAUNCHER_REOPEN";

struct BackendOptions {
    settings::ConfigEditorOptions config;
    settings::FFlagsFiles fflags;
    std::filesystem::path asset_overlay;
    settings::CachePaths cache;
    std::filesystem::path config_root;
    std::filesystem::path font_dir;
    std::filesystem::path replacements_dir;
    std::filesystem::path logs_root;
    std::filesystem::path texture_overrides;
    std::filesystem::path data_root;
    std::filesystem::path server_history;
    // NIGHTCAP_LAUNCHER_ACCENT's accent, shown over the file's until an accent or theme is picked.
    std::string accent_override;
    // The game's saved Roblox sign-in; empty keeps share links from joining.
    std::filesystem::path sign_in_file;
    // Place icons the server list keeps; empty shows none.
    std::filesystem::path thumbnails;
    // Off in tests and ui_shots: the server list never asks Roblox.
    bool online = true;
    // The user's hicolor icon folder; empty leaves out the App icon card.
    std::filesystem::path icon_theme_root;
    // Set when Settings runs from an AppImage.
    bool appimage = false;
    std::filesystem::path app_menu_entry;
    std::filesystem::path appimage_icon;
    std::filesystem::path studio_menu_entry;
    std::filesystem::path appimage_studio_icon;
    LinkPlaces links;
    desktop::StudioEntryPlaces studio_entry;
    // Empty in a Flatpak, which can't write the host's folders.
    desktop::GameShortcutPlaces shortcuts;
    StudioMcpSetup studio_mcp;
    // Studio's preferences, which hold what it opened lately, and where the paths in them really are.
    std::filesystem::path studio_preferences;
    std::vector<std::pair<std::string, std::filesystem::path>> studio_path_prefixes;
    std::filesystem::path home;
    std::function<void(const std::filesystem::path&)> refresh_app_cache;
    std::optional<std::filesystem::path> updater;
    std::optional<instance::InstanceDir> running;
    std::filesystem::path game_program;
    // This launcher's own program, left waiting for the game to close when it should reopen.
    std::filesystem::path launcher_program;
    // What starts the newly installed Nightcap after its update: the AppImage file, or the game program.
    std::filesystem::path restart_program;
    // A start that opened the launcher to update Roblox first; it runs once Roblox can join games.
    std::vector<std::string> pending_join;
    std::shared_ptr<settings::AudioDeviceSource> audio;
    std::shared_ptr<settings::GpuSource> gpus;
    // Empty in tests and ui_shots: nothing is asked and VRR stays selectable.
    VrrSource vrr;
    bool watch_files = true;
    // The GPU was wanted and didn't start, so the launcher draws on the CPU.
    bool gpu_failed = false;
    // From kLauncherReopenVariable, which RunLauncher sets before starting itself again; a reopened launcher never
    // reopens, so a renderer that won't change can't loop.
    std::optional<LauncherReopen> reopened;

    static BackendOptions FromEnvironment(const runtime::Environment& environment);
};

class Backend : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(nightcap::ui::ConfigController* config READ config CONSTANT)
    Q_PROPERTY(nightcap::ui::RecordList* pages READ pages CONSTANT)
    Q_PROPERTY(nightcap::ui::FFlagsController* fflags READ fflags CONSTANT)
    Q_PROPERTY(nightcap::ui::FontController* font READ font CONSTANT)
    Q_PROPERTY(nightcap::ui::ReplacementsController* replacements READ replacements CONSTANT)
    Q_PROPERTY(nightcap::ui::AudioController* audio READ audio CONSTANT)
    Q_PROPERTY(nightcap::ui::GpuController* gpus READ gpus CONSTANT)
    Q_PROPERTY(nightcap::ui::StorageController* storage READ storage CONSTANT)
    Q_PROPERTY(nightcap::ui::UpdatesController* updates READ updates CONSTANT)
    Q_PROPERTY(nightcap::ui::NightcapUpdatesController* nightcapUpdates READ nightcapUpdates CONSTANT)
    Q_PROPERTY(nightcap::ui::RestartController* restart READ restart CONSTANT)
    Q_PROPERTY(nightcap::ui::LaunchController* launch READ launch CONSTANT)
    Q_PROPERTY(nightcap::ui::StudioController* studio READ studio CONSTANT)
    // "player" or "studio": which app the launcher shows, kept across starts.
    Q_PROPERTY(QString side READ side WRITE setSide NOTIFY sideChanged)
    Q_PROPERTY(nightcap::ui::ServersController* servers READ servers CONSTANT)
    Q_PROPERTY(nightcap::ui::ShortcutsController* shortcuts READ shortcuts CONSTANT)
    Q_PROPERTY(nightcap::ui::ExperiencesController* experiences READ experiences CONSTANT)
    Q_PROPERTY(nightcap::ui::SearchIndex* search READ search CONSTANT)
    Q_PROPERTY(nightcap::ui::PresencePreview* presence READ presence CONSTANT)
    Q_PROPERTY(nightcap::ui::AppInfo* app READ app CONSTANT)
    Q_PROPERTY(nightcap::ui::AppIconController* appIcon READ appIcon CONSTANT)
    Q_PROPERTY(nightcap::ui::AppIconController* studioIcon READ studioIcon CONSTANT)
    Q_PROPERTY(nightcap::ui::LinksController* links READ links CONSTANT)
    Q_PROPERTY(nightcap::ui::LinksController* studioLinks READ studio_links CONSTANT)
    Q_PROPERTY(nightcap::ui::LinksController* placeFiles READ place_files CONSTANT)
    Q_PROPERTY(nightcap::ui::StudioMenuController* studioMenu READ studioMenu CONSTANT)
    Q_PROPERTY(nightcap::ui::StudioMcpController* studioMcp READ studioMcp CONSTANT)
    Q_PROPERTY(nightcap::ui::LaunchOptionsController* launchOptions READ launchOptions CONSTANT)
    Q_PROPERTY(nightcap::ui::ThemeController* theme READ theme CONSTANT)
    Q_PROPERTY(nightcap::ui::BackgroundController* background READ background CONSTANT)
    Q_PROPERTY(bool desktopBlur READ desktopBlur NOTIFY desktopBlurChanged)
    Q_PROPERTY(bool scenes READ scenes CONSTANT)
    Q_PROPERTY(bool gpuFailed READ gpuFailed CONSTANT)
    // card, width, height, maximized; empty unless this launcher reopened itself.
    Q_PROPERTY(QVariantMap reopened READ reopened CONSTANT)
    Q_PROPERTY(nightcap::ui::Desktop* desktop READ desktop CONSTANT)
    Q_PROPERTY(bool pendingJoin READ pendingJoin NOTIFY joinChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool statusUndo READ statusUndo NOTIFY statusChanged)
    Q_PROPERTY(int statusSerial READ statusSerial NOTIFY statusChanged)

public:
    explicit Backend(BackendOptions options, QObject* parent = nullptr);
    ~Backend() override;

    ConfigController* config() const { return config_; }
    RecordList* pages() const { return pages_; }
    FFlagsController* fflags() const { return fflags_; }
    FontController* font() const { return font_; }
    ReplacementsController* replacements() const { return replacements_; }
    AudioController* audio() const { return audio_; }
    GpuController* gpus() const { return gpus_; }
    StorageController* storage() const { return storage_; }
    UpdatesController* updates() const { return updates_; }
    NightcapUpdatesController* nightcapUpdates() const { return nightcap_updates_; }
    RestartController* restart() const { return restart_; }
    bool showsServerLocation() const { return StoredBool("overlay.location"); }
    QString afterPlay() const { return Stored("launcher.after_play"); }
    LaunchController* launch() const { return launch_; }
    StudioController* studio() const { return studio_; }
    QString side() const { return side_; }
    void setSide(const QString& side);
    ServersController* servers() const { return servers_; }
    ShortcutsController* shortcuts() const { return shortcuts_; }
    ExperiencesController* experiences() const { return experiences_; }
    SearchIndex* search() const { return search_; }
    PresencePreview* presence() const { return presence_; }
    AppInfo* app() const { return app_; }
    AppIconController* appIcon() const { return app_icon_; }
    AppIconController* studioIcon() const { return studio_icon_; }
    LinksController* links() const { return links_; }
    LinksController* studio_links() const { return studio_links_; }
    LinksController* place_files() const { return place_files_; }
    StudioMenuController* studioMenu() const { return studio_menu_; }
    StudioMcpController* studioMcp() const { return studio_mcp_; }
    LaunchOptionsController* launchOptions() const { return launch_options_; }
    ThemeController* theme() const { return theme_; }
    BackgroundController* background() const { return background_; }
    // Whether the desktop can blur behind the window, so its switch is worth showing. Checked again on activate().
    bool desktopBlur() const { return desktop_blur_; }
    void set_blur_check(std::function<bool()> check) { blur_check_ = std::move(check); }
    // Whether this build carries the Scene backgrounds' shader.
    bool scenes() const;
    bool gpuFailed() const { return options_.gpu_failed; }
    QVariantMap reopened() const;
    // What reopen() asked for, read once the event loop has ended.
    const std::optional<LauncherReopen>& reopen_request() const { return reopen_request_; }
    Desktop* desktop() const { return desktop_; }
    Worker* worker() { return &worker_; }
    Worker* network_worker() { return &network_worker_; }
    QString status() const { return status_; }
    bool statusUndo() const { return status_undo_; }
    int statusSerial() const { return status_serial_; }
    bool pendingJoin() const { return !pending_join_.empty(); }
    // A start from a second launcher, or the game, that waits for a Roblox update.
    void SetPendingJoin(std::vector<std::string> arguments);

    Q_INVOKABLE void start();
    Q_INVOKABLE void activate();
    Q_INVOKABLE void say(const QString& status);
    Q_INVOKABLE void clearStatus();
    // Runs the waiting start now, even with Roblox out of date.
    Q_INVOKABLE void joinNow();
    // Asks RunLauncher to start the launcher again, showing `card` at this size.
    Q_INVOKABLE void reopen(const QString& card, int width, int height, bool maximized);
    void set_game_end_poll(std::chrono::milliseconds poll);

signals:
    void statusChanged();
    void desktopBlurChanged();
    void joinChanged();
    void sideChanged();
    void clearCacheRequested();
    // The game window showed after Play: "keep", "minimize" or "close", from launcher.after_play.
    void gameShown(const QString& after_play);
    // The game closed after "minimize" with launcher.reopen_after_game on.
    void gameEnded();
    void reopenRequested();

private:
    void OnAction(const QString& key);
    void SetStatus(const QString& status, bool undo);
    QString Stored(const char* key) const;
    bool StoredBool(const char* key) const;
    void AutoUpdate();
    bool TryUpdateStudio();
    bool TryInstallNightcap();
    void JoinIfReady();
    void OnGameShown();
    void RecheckBlur();
    void CheckGameEnd();
    bool LeaveLauncherWaiting();

    BackendOptions options_;
    Worker worker_;
    // Update checks wait on the network; on worker_ they held up every page's local loads.
    Worker network_worker_;
    Desktop* desktop_;
    ConfigController* config_;
    RecordList* pages_;
    FFlagsController* fflags_;
    FontController* font_;
    ReplacementsController* replacements_;
    AudioController* audio_;
    GpuController* gpus_;
    VrrController* vrr_;
    StorageController* storage_;
    UpdatesController* updates_;
    NightcapUpdatesController* nightcap_updates_;
    RestartController* restart_;
    LaunchController* launch_;
    StudioController* studio_;
    QString side_ = QStringLiteral("player");
    ServersController* servers_;
    ShortcutsController* shortcuts_;
    ExperiencesController* experiences_;
    SearchIndex* search_;
    PresencePreview* presence_;
    AppInfo* app_;
    AppIconController* app_icon_;
    AppIconController* studio_icon_;
    LinksController* links_;
    LinksController* studio_links_;
    LinksController* place_files_;
    StudioMenuController* studio_menu_;
    StudioMcpController* studio_mcp_;
    LaunchOptionsController* launch_options_;
    ThemeController* theme_;
    BackgroundController* background_;
    FileWatch* watch_ = nullptr;
    FileWatch* installed_watch_ = nullptr;
    QTimer* game_watch_ = nullptr;
    QTimer* game_end_watch_ = nullptr;
    int game_end_quiet_ = 0;
    bool raise_on_game_end_ = false;
    std::vector<std::string> pending_join_;
    // Waits for the game to close before installing anything.
    bool waiting_for_game_ = false;
    bool waiting_for_studio_ = false;
    bool nightcap_tried_ = false;
    std::function<bool()> blur_check_ = &DesktopBlur::Available;
    bool desktop_blur_ = DesktopBlur::Available();
    QString status_;
    bool status_undo_ = false;
    int status_serial_ = 0;
    std::optional<LauncherReopen> reopen_request_;
};

}
