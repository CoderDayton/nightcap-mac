// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/backend.h"

#include "bridge/pages.h"
#include "bridge/value_convert.h"

#include <QTimer>

#include "nightcap/runtime/build_info.h"
#include "nightcap/runtime/helper_program.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/settings/sdl_audio_devices.h"
#include "nightcap/desktop/app_menu.h"
#include "nightcap/settings/update_validator.h"
#include "nightcap/session/server_history.h"
#include "nightcap/update/client.h"

namespace nightcap::ui {

BackendOptions BackendOptions::FromEnvironment(const runtime::Environment& environment) {
  const runtime::Paths paths = runtime::Paths::FromEnvironment(environment);
  BackendOptions options;
  options.config = {paths.config_file(), paths.config_file_0x(), {settings::UpdatesValidator()}};
  options.fflags = settings::FFlagsFiles::In(paths.config_root());
  options.sky = {paths.asset_overlay_dir(), paths.sky_library_dir(), {}};
  if (const std::filesystem::path client = update::active_client_executable(paths); !client.empty()) {
    options.sky.client_resources = client.parent_path().parent_path() / "Resources";
  }
  options.cache = {runtime::RobloxDataRoot(paths), runtime::RobloxDataLockPath(paths)};
  options.fleasion.home = paths.home();
  options.config_root = paths.config_root();
  options.font_dir = paths.custom_font_dir();
  options.replacements_dir = paths.replacements_dir();
  options.logs_root = paths.logs_root();
  options.texture_overrides = paths.texture_override_dir();
  options.data_root = paths.data_root();
  options.server_history = session::ServerHistoryFile(paths.state_root());
  options.thumbnails = paths.cache_root() / "thumbnails";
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
  }
  // The desktop never reads the Flatpak's own mimeapps.list.
  if (environment.HasNonEmpty("FLATPAK_ID")) {
    options.links.install = "flatpak";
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
  options.vr_places = vr::RuntimePlaces{paths.home(), environment.Get("XDG_DATA_HOME").value_or(""),
                                        environment.Get("XDG_CONFIG_HOME").value_or(""),
                                        environment.Get("XDG_CONFIG_DIRS").value_or("")};
  options.vr_runtime_forced = environment.Get("XR_RUNTIME_JSON");
  options.vr_runtime_env = environment.Get("NIGHTCAP_VR_RUNTIME");
  options.audio = settings::MakeSdlAudioDeviceSource();
  return options;
}

Backend::Backend(BackendOptions options, QObject* parent)
    : QObject(parent),
      options_(std::move(options)),
      desktop_(new Desktop(this)),
      config_(new ConfigController(options_.config, this)),
      pages_(BuildPages(*config_, this, !options_.icon_theme_root.empty(), options_.appimage)),
      fflags_(new FFlagsController(options_.fflags, &worker_, this)),
      sky_(new SkyController(options_.sky, &worker_, this)),
      font_(new FontController(options_.font_dir, &worker_, this)),
      replacements_(new ReplacementsController(options_.replacements_dir, &worker_, this)),
      fleasion_(new FleasionController(config_, &worker_, options_.fleasion, this)),
      audio_(new AudioController(config_, &worker_, options_.audio, this)),
      storage_(new StorageController(options_.cache, options_.running, &worker_, this)),
      updates_(new UpdatesController(options_.data_root, options_.updater, &worker_, this)),
      // Offline backends (tests, ui_shots) never ask GitHub.
      nightcap_updates_(new NightcapUpdatesController(ToQString(runtime::CurrentBuildInfo().version),
                                                      options_.online ? options_.updater : std::nullopt, &worker_,
                                                      this)),
      restart_(new RestartController(settings::RunningNightcap(options_.running), &worker_, this)),
      launch_(new LaunchController(options_.game_program, this)),
      servers_(new ServersController(options_.server_history, options_.config.config_file, launch_, options_.online,
                                     this)),
      search_(new SearchIndex(this, options_.appimage)),
      presence_(new PresencePreview(config_, this)),
      app_(new AppInfo(options_.logs_root, desktop_, &worker_, this)),
      app_icon_(new AppIconController(options_.icon_theme_root, options_.data_root / "app-icon", this)),
      links_(new LinksController(options_.links, this)) {
  app_icon_->KeepDefaultFor(options_.app_menu_entry, options_.appimage_icon);
  servers_->set_thumbnail_dir(options_.thumbnails);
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
  connect(sky_, &SkyController::applied, this, applied);
  connect(font_, &FontController::applied, this, applied);
  connect(replacements_, &ReplacementsController::applied, this, applied);
  connect(desktop_, &Desktop::failed, this, &Backend::say);
  connect(app_icon_, &AppIconController::applied, this, &Backend::say);
  connect(config_, &ConfigController::saved, this, &Backend::CheckVrRuntime);
  connect(config_, &ConfigController::refreshed, this, &Backend::CheckVrRuntime);
  // The game can take a while to answer (it may update the client first):
  // look every 2 s until it shows up, so Play can't start a second copy.
  auto* watch = new QTimer(this);
  watch->setInterval(2000);
  connect(watch, &QTimer::timeout, restart_, &RestartController::probe);
  connect(launch_, &LaunchController::launched, watch, qOverload<>(&QTimer::start));
  connect(restart_, &RestartController::changed, this, [this] {
    if (restart_->running()) launch_->Shown();
  });
  connect(launch_, &LaunchController::shown, this, [this] { emit gameShown(Stored("launcher.after_play")); });
  connect(config_, &ConfigController::saved, servers_, &ServersController::load);
  connect(launch_, &LaunchController::changed, this, [this, watch] {
    if (!launch_->starting()) watch->stop();
  });
  if (options_.watch_files) {
    watch_ = new FileWatch({options_.config.config_file, options_.fflags.fflags, options_.fflags.presets,
                            options_.server_history},
                           this);
    connect(watch_, &FileWatch::changed, this, &Backend::activate);
  }
}

Backend::~Backend() = default;

void Backend::start() {
  CheckVrRuntime();
  restart_->probe();
  fflags_->load();
  updates_->load();
  servers_->load();
}

void Backend::activate() {
  config_->refresh();
  fflags_->OnFilesChanged();
  restart_->probe();
  CheckVrRuntime();
  servers_->load();
  links_->Recheck();
}

QString Backend::Stored(const char* key) const {
  const settings::ConfigEditor* editor = config_->editor();
  const settings::Setting* setting = settings::FindSetting(key);
  if (editor == nullptr || setting == nullptr) return {};
  const settings::Value value = settings::EffectiveValue(*setting, editor->Stored(key));
  const auto* text = std::get_if<std::string>(&value);
  return text != nullptr ? ToQString(*text) : QString();
}

void Backend::CheckVrRuntime() {
#ifndef NIGHTCAP_HAS_VR
  launch_->SetVrMissing(tr("This build of Nightcap can't play in a headset"));
  return;
#endif
  if (!options_.vr_places) return;
  std::string choice = "auto";
  if (options_.vr_runtime_env && !options_.vr_runtime_env->empty()) {
    choice = *options_.vr_runtime_env;
  } else if (const settings::ConfigEditor* editor = config_->editor()) {
    if (const settings::Setting* setting = settings::FindSetting("vr.runtime")) {
      const settings::Value value = settings::EffectiveValue(*setting, editor->Stored("vr.runtime"));
      if (const auto* text = std::get_if<std::string>(&value)) choice = *text;
    }
  }
  const std::optional<std::string_view> forced =
      options_.vr_runtime_forced ? std::optional<std::string_view>(*options_.vr_runtime_forced) : std::nullopt;
  const auto exists = [](const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_regular_file(path, error);
  };
  const std::string missing = vr::MissingRuntime(choice, forced, *options_.vr_places, exists);
  launch_->SetVrMissing(ToQString(missing));
  if (SettingItem* runtime = config_->Find("vr.runtime")) {
    QVariantMap notes;
    for (const char* known : {"steamvr", "monado", "wivrn"}) {
      if (!vr::ChooseRuntime(known, {}, options_.vr_places->home, options_.vr_places->data_home, exists).error.empty()) {
        notes.insert(QString::fromLatin1(known), tr("not installed"));
      }
    }
    runtime->SetChoiceNotes(std::move(notes));
  }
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
    case settings::Action::kOpenConfigFolder:
      desktop_->openFolder(ToQString(options_.config_root));
      break;
    case settings::Action::kOpenAssetFolder:
      desktop_->openFolder(ToQString(options_.sky.asset_overlay));
      break;
    case settings::Action::kOpenTexturesFolder:
      desktop_->openFolder(ToQString(options_.texture_overrides));
      break;
    case settings::Action::kOpenSkyLibrary:
      desktop_->openFolder(ToQString(options_.sky.library));
      break;
    case settings::Action::kClearCache:
      emit clearCacheRequested();
      break;
    case settings::Action::kPickSky:
    case settings::Action::kPickFont:
    case settings::Action::kNone:
      break;
  }
}

}
