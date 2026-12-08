// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QFileInfo>

#include <cstdio>

#include "bridge/sky_controller.h"
#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

QString KeptNote(const std::optional<std::string>& kept_as) {
    return kept_as ? SkyController::tr(" The sky you had is kept as %1.").arg(ToQString(*kept_as)) : QString();
}

QString ImportNote(const settings::ImportSummary& summary) {
    const int added = static_cast<int>(summary.added.size());
    QString note;
    if (summary.cancelled) {
        note = added == 0   ? SkyController::tr("Import cancelled.")
               : added == 1 ? SkyController::tr("Import cancelled after 1 sky.")
                            : SkyController::tr("Import cancelled after %1 skies.").arg(added);
    } else if (added == 1) {
        note = SkyController::tr("Added %1.").arg(ToQString(summary.added.front()));
    } else {
        note = added == 0 ? SkyController::tr("No skies were added.") : SkyController::tr("Added %1 skies.").arg(added);
    }
    if (!summary.skipped.empty()) {
        note += SkyController::tr(" Not added:");
        for (std::size_t i = 0; i < summary.skipped.size() && i < 2; ++i) {
            note += QStringLiteral(" %1 (%2).")
                        .arg(ToQString(summary.skipped[i].item), ToQString(summary.skipped[i].reason));
        }
        if (summary.skipped.size() > 2) {
            note += SkyController::tr(" %1 more.").arg(summary.skipped.size() - 2);
        }
    }
    for (const settings::SkippedSky& skipped : summary.skipped) {
        std::fprintf(stderr, "  [sky] not imported: %s\n", skipped.item.c_str());
    }
    return note + KeptNote(summary.kept_as);
}

}

void SkyController::use(const QString& kind, const QString& name) {
    if (busy_ || kind == QLatin1String("custom")) return;
    const int row = kind == QLatin1String("roblox") ? 0 : tiles_.Find("name", name);
    if (row < 0) return;
    const QVariantList& tile = tiles_.at(row);
    if (tile[3].toBool() && !tile[5].toBool()) return;
    Begin();
    const bool roblox = row == 0;
    worker_->Run(
        this,
        [paths = paths_, roblox, name = name.toStdString()](std::stop_token stop) {
            settings::SkyStore store(paths);
            return roblox ? store.UseRoblox(stop) : store.Use(name, stop);
        },
        [this, roblox, name](Result<settings::UseResult> result) {
            if (!result) return End(QString(), ToQString(result.error().message), false);
            const QString sky = roblox ? tr("Roblox's own") : name;
            End(tr("Sky set to %1.").arg(sky) + KeptNote(result->kept_as), QString(), !result->cancelled);
        });
}

void SkyController::importFrom(const QUrl& source) {
    if (busy_ || !source.isLocalFile()) return;
    Begin();
    const QString file = QFileInfo(source.toLocalFile()).fileName();
    progress_ = tr("Importing “%1”…").arg(file);
    emit changed();
    const QPointer<QObject> self(this);
    import_ = worker_->Run(
        this,
        [paths = paths_, from = ToPath(source.toLocalFile()), self, this, file](std::stop_token stop) {
            settings::SkyStore store(paths);
            return store.Import(from, stop, [&](std::string_view item) {
                Worker::Post(self, [this, file, item = ToQString(item)] {
                    if (import_ == 0) return;
                    progress_ = tr("Importing “%1” · %2").arg(file, item);
                    emit changed();
                });
            });
        },
        [this](Result<settings::ImportSummary> result) {
            if (!result) return End(QString(), ToQString(result.error().message), false);
            End(ImportNote(*result), QString(), result->switched_to.has_value());
        },
        OnQuit::kCancel);
}

void SkyController::cancelImport() {
    if (import_ != 0) worker_->Cancel(import_);
}

void SkyController::remove(const QString& name) {
    if (busy_) return;
    Begin();
    worker_->Run(
        this,
        [paths = paths_, name = name.toStdString()](std::stop_token) { return settings::SkyStore(paths).Remove(name); },
        [this, name](Result<std::string> result) {
            if (!result) return End(QString(), ToQString(result.error().message), false);
            removed_ = std::move(*result);
            End(tr("Removed %1.").arg(name), QString(), false);
        });
}

void SkyController::undoRemove() {
    if (busy_ || removed_.empty()) return;
    std::string removed = std::exchange(removed_, {});
    Begin();
    worker_->Run(
        this,
        [paths = paths_, removed = std::move(removed)](std::stop_token) {
            return settings::SkyStore(paths).Restore(removed);
        },
        [this](Result<void> result) {
            if (!result) return End(QString(), ToQString(result.error().message), false);
            End(tr("Put the sky back."), QString(), false);
        });
}

void SkyController::rename(const QString& name, const QString& to) {
    if (busy_) return;
    Begin();
    worker_->Run(
        this,
        [paths = paths_, name = name.toStdString(), to = to.toStdString()](std::stop_token) {
            return settings::SkyStore(paths).Rename(name, to);
        },
        [this, name, to](Result<void> result) {
            if (!result) return End(QString(), ToQString(result.error().message), false);
            End(tr("Renamed %1 to %2.").arg(name, to.trimmed()), QString(), false);
        });
}

void SkyController::keepCustom() {
    if (busy_) return;
    Begin();
    worker_->Run(
        this, [paths = paths_](std::stop_token stop) { return settings::SkyStore(paths).KeepCustom(stop); },
        [this](Result<std::optional<std::string>> result) {
            if (!result) return End(QString(), ToQString(result.error().message), false);
            End(*result ? tr("Added to the library as %1.").arg(ToQString(**result)) : QString(), QString(), false);
        });
}

}
