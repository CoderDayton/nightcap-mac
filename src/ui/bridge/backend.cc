// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/backend.h"

#include "bridge/pages.h"
#include "bridge/value_convert.h"
#include "nightcap/runtime/paths.h"
#include "nightcap/runtime/roblox_cache.h"
#include "nightcap/settings/sdl_audio_devices.h"
#include "nightcap/settings/update_validator.h"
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
  options.logs_root = paths.logs_root();
  options.texture_overrides = paths.texture_override_dir();
  options.data_root = paths.data_root();
  options.updater = update::find_updater(environment);
  options.running = instance::InstanceDir::from_environment();
  options.audio = settings::MakeSdlAudioDeviceSource();
  return options;
}

Backend::Backend(BackendOptions options, QObject* parent)
    : QObject(parent),
      options_(std::move(options)),
      desktop_(new Desktop(this)),
      config_(new ConfigController(options_.config, this)),
      pages_(BuildPages(*config_, this)),
      fflags_(new FFlagsController(options_.fflags, &worker_, this)),
      sky_(new SkyController(options_.sky, &worker_, this)),
      font_(new FontController(options_.font_dir, &worker_, this)),
      fleasion_(new FleasionController(config_, &worker_, options_.fleasion, this)),
      audio_(new AudioController(config_, &worker_, options_.audio, this)),
      storage_(new StorageController(options_.cache, options_.running, &worker_, this)),
      updates_(new UpdatesController(options_.data_root, options_.updater, &worker_, this)),
      restart_(new RestartController(settings::RunningNightcap(options_.running), &worker_, this)),
      search_(new SearchIndex(this)),
      presence_(new PresencePreview(config_, this)),
      app_(new AppInfo(options_.logs_root, desktop_, &worker_, this)) {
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
  connect(desktop_, &Desktop::failed, this, &Backend::say);
  if (options_.watch_files) {
    watch_ = new FileWatch({options_.config.config_file, options_.fflags.fflags, options_.fflags.presets}, this);
    connect(watch_, &FileWatch::changed, this, &Backend::activate);
  }
}

Backend::~Backend() = default;

void Backend::start() {
  restart_->probe();
  fflags_->load();
}

void Backend::activate() {
  config_->refresh();
  fflags_->OnFilesChanged();
  restart_->probe();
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
