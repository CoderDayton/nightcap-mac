// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/font_controller.h"

#include <QFileInfo>

#include "bridge/value_convert.h"

namespace nightcap::ui {

FontController::FontController(std::filesystem::path font_dir, Worker* worker, QObject* parent)
    : QObject(parent), font_dir_(std::move(font_dir)), worker_(worker) {}

QString FontController::family() const {
    if (!current_) return tr("Roblox's fonts");
    return current_->family.empty() ? ToQString(current_->file.filename()) : ToQString(current_->family);
}

// A new pick can keep the old file name; the revision makes FontLoader read it again.
QUrl FontController::file() const {
    if (!current_) return {};
    QUrl url = QUrl::fromLocalFile(ToQString(current_->file));
    url.setQuery(QStringLiteral("v=%1").arg(revision_));
    return url;
}

template <typename Work>
void FontController::Run(Work work, QString status) {
    if (busy_) return;
    busy_ = true;
    error_.clear();
    emit changed();
    worker_->Run(this, std::move(work), [this, status](Outcome outcome) {
        busy_ = false;
        if (outcome) {
            current_ = std::move(*outcome);
            ++revision_;
            if (!status.isEmpty()) emit applied(status.arg(family()));
        } else {
            error_ = ToQString(outcome.error().message);
        }
        emit changed();
    });
}

void FontController::load() {
    Run([dir = font_dir_](std::stop_token) -> Outcome { return settings::CurrentFont(dir); }, QString());
}

void FontController::choose(const QUrl& file) {
    const std::filesystem::path source = ToPath(file.toLocalFile());
    const QString name = QFileInfo(file.toLocalFile()).fileName();
    Run(
        [source, dir = font_dir_, name](std::stop_token) -> Outcome {
            if (!settings::FontFamily(source)) {
                return fail(FontController::tr("%1 is not a font Nightcap can read.").arg(name).toStdString());
            }
            Result<settings::InstalledFont> installed = settings::InstallFont(source, dir);
            if (!installed) return std::unexpected(installed.error());
            return std::optional<settings::InstalledFont>(std::move(*installed));
        },
        tr("Font set to %1"));
}

void FontController::remove() {
    Run(
        [dir = font_dir_](std::stop_token) -> Outcome {
            const Result<void> removed = settings::RemoveFont(dir);
            if (!removed) return std::unexpected(removed.error());
            return std::optional<settings::InstalledFont>();
        },
        tr("Font set back to %1"));
}

QString FontController::folder() const { return ToQString(font_dir_); }

void FontController::dismiss() {
    error_.clear();
    emit changed();
}

}
