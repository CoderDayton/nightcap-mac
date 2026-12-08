// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/sky_controller.h"

#include <system_error>

#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

SkyController::Snapshot Scan(const settings::SkyPaths& paths) {
    SkyController::Snapshot snapshot;
    const settings::SkyStore store(paths);
    Result<std::vector<std::string>> library = store.List();
    if (!library) {
        snapshot.error = library.error().message;
        return snapshot;
    }
    snapshot.library = std::move(*library);
    if (Result<settings::InstalledSky> installed = store.Installed()) {
        snapshot.installed = std::move(*installed);
    } else {
        snapshot.error = installed.error().message;
    }
    for (const std::string& name : snapshot.library) {
        std::error_code error;
        if (std::filesystem::exists(settings::PreviewFile(paths.library, name), error)) snapshot.previews.insert(name);
    }
    snapshot.needing = store.NeedingPreview();
    if (!paths.client_resources.empty() && !settings::RobloxPreviewCurrent(paths.library, paths.client_resources)) {
        settings::MakeRobloxPreview(paths.library, paths.client_resources);
    }
    std::error_code error;
    snapshot.roblox_preview = std::filesystem::exists(settings::RobloxPreviewFile(paths.library), error);
    return snapshot;
}

}

SkyController::SkyController(settings::SkyPaths paths, Worker* worker, QObject* parent)
    : QObject(parent),
      paths_(std::move(paths)),
      worker_(worker),
      tiles_({"name", "label", "kind", "current", "preview", "reusable"}, this) {}

SkyController::~SkyController() { previews_.reset(); }

QString SkyController::libraryFolder() const { return ToQString(paths_.library); }

QString SkyController::folderOf(const QString& name) const { return ToQString(paths_.library / name.toStdString()); }

QUrl SkyController::PreviewUrl(const std::string& name) const {
    return QUrl::fromLocalFile(ToQString(settings::PreviewFile(paths_.library, name)));
}

void SkyController::load() {
    if (loading_) return;
    loading_ = true;
    worker_->Run(
        this, [paths = paths_](std::stop_token) { return Scan(paths); },
        [this](Snapshot snapshot) {
            loading_ = false;
            Show(snapshot);
        },
        OnQuit::kCancel);
}

void SkyController::Show(const Snapshot& snapshot) {
    if (!snapshot.error.empty()) {
        error_ = ToQString(snapshot.error);
        emit changed();
    }
    const settings::InstalledSky& installed = snapshot.installed;
    const bool custom = installed.kind == settings::SkyKind::kCustom;
    QList<QVariantList> records;
    records.append(
        {QString(), tr("Roblox"), QStringLiteral("roblox"), installed.kind == settings::SkyKind::kRoblox,
         snapshot.roblox_preview ? QUrl::fromLocalFile(ToQString(settings::RobloxPreviewFile(paths_.library))) : QUrl(),
         false});
    if (custom) records.append({QString(), tr("Custom"), QStringLiteral("custom"), true, QUrl(), false});
    for (const std::string& name : snapshot.library) {
        const bool current = installed.kind == settings::SkyKind::kLibrary && installed.name == name;
        records.append(
            {ToQString(name), ToQString(name), QStringLiteral("library"), current,
             snapshot.previews.contains(name) ? PreviewUrl(name) : QUrl(), current && installed.indoor_missing});
    }
    std::vector<std::string> names = snapshot.library;
    if (custom) names.emplace_back();
    if (names != shown_ || tiles_.count() != records.size()) {
        shown_ = std::move(names);
        tiles_.Replace(std::move(records));
    } else {
        for (int row = 0; row < tiles_.count(); ++row) {
            tiles_.Set(row, "current", records[row][3]);
            tiles_.Set(row, "preview", records[row][4]);
            tiles_.Set(row, "reusable", records[row][5]);
        }
    }
    if (snapshot.needing.empty()) return;
    if (previews_ == nullptr) {
        previews_ = std::make_unique<settings::PreviewGenerator>(
            paths_.library, [self = QPointer<QObject>(this), this](std::string_view name, settings::PreviewMade made) {
                Worker::Post(self, [this, name = ToQString(name), made] {
                    OnPreview(name, made == settings::PreviewMade::kMade);
                });
            });
    }
    previews_->Enqueue(snapshot.needing);
}

void SkyController::OnPreview(const QString& name, bool made) {
    const int row = tiles_.Find("name", name);
    if (made && row > 0) tiles_.Set(row, "preview", PreviewUrl(name.toStdString()));
}

void SkyController::Begin() {
    busy_ = true;
    removed_.clear();
    note_.clear();
    error_.clear();
    emit changed();
}

void SkyController::End(const QString& note, const QString& error, bool was_applied) {
    busy_ = false;
    import_ = 0;
    progress_.clear();
    note_ = note;
    error_ = error;
    emit changed();
    if (was_applied) emit applied(note);
    load();
}

void SkyController::dismiss() {
    removed_.clear();
    note_.clear();
    error_.clear();
    emit changed();
}

}
