// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/replacements_controller.h"

#include <QVariantMap>

#include "bridge/value_convert.h"
#include "nightcap/settings/replacements.h"

namespace nightcap::ui {
namespace {

using settings::ReplacementKind;
using settings::ReplacementSlot;

std::vector<std::optional<std::filesystem::path>> Scan(const std::filesystem::path& store) {
    std::vector<std::optional<std::filesystem::path>> picks;
    for (const ReplacementSlot& slot : settings::ReplacementSlots()) picks.push_back(CurrentReplacement(store, slot));
    return picks;
}

QString KindName(const ReplacementSlot& slot) {
    return slot.kind == ReplacementKind::kCursor ? QStringLiteral("cursor") : QStringLiteral("sound");
}

}

ReplacementsController::ReplacementsController(std::filesystem::path store, Worker* worker, QObject* parent)
    : QObject(parent), store_(std::move(store)), worker_(worker) {}

QVariantList ReplacementsController::Slots(bool cursors) const {
    QVariantList list;
    const auto every = settings::ReplacementSlots();
    for (std::size_t i = 0; i < every.size(); ++i) {
        if ((every[i].kind == ReplacementKind::kCursor) != cursors) continue;
        const std::optional<std::filesystem::path>* pick = i < picks_.size() ? &picks_[i] : nullptr;
        const bool custom = pick != nullptr && pick->has_value();
        QVariantMap entry;
        entry.insert(QStringLiteral("id"), ToQString(every[i].id));
        entry.insert(QStringLiteral("label"), ToQString(every[i].label));
        entry.insert(QStringLiteral("custom"), custom);
        entry.insert(QStringLiteral("name"), custom ? ToQString((*pick)->filename()) : tr("Roblox's"));
        QUrl file;
        if (custom) {
            // A new pick with the old file's name keeps its path; the stamp makes the preview reload.
            file = QUrl::fromLocalFile(ToQString(**pick));
            std::error_code error;
            const auto stamp = std::filesystem::last_write_time(**pick, error);
            if (!error) file.setQuery(QStringLiteral("v=%1").arg(stamp.time_since_epoch().count()));
        }
        entry.insert(QStringLiteral("file"), file);
        list.append(entry);
    }
    return list;
}

QVariantList ReplacementsController::cursors() const { return Slots(true); }
QVariantList ReplacementsController::sounds() const { return Slots(false); }

// Each request clears the last error when it is made; queued work must not wipe an error raised meanwhile.
template <typename Work>
void ReplacementsController::Run(Work work, QString status, QString kind) {
    error_.clear();
    error_kind_.clear();
    Start(std::move(work), std::move(status), std::move(kind));
}

template <typename Work>
void ReplacementsController::Start(Work work, QString status, QString kind) {
    if (busy_) {
        waiting_.push_back(
            [this, work = std::move(work), status, kind]() mutable { Start(std::move(work), status, kind); });
        emit changed();
        return;
    }
    busy_ = true;
    emit changed();
    worker_->Run(this, std::move(work), [this, status, kind](Result<Picks> outcome) {
        busy_ = false;
        if (outcome) {
            picks_ = std::move(*outcome);
            if (!status.isEmpty()) emit applied(status);
        } else {
            error_ = ToQString(outcome.error().message);
            error_kind_ = kind;
        }
        emit changed();
        if (!waiting_.empty()) {
            std::function<void()> next = std::move(waiting_.front());
            waiting_.erase(waiting_.begin());
            next();
        }
    });
}

// Reopening the page must not hide an error from the last pick.
void ReplacementsController::load() {
    Start([store = store_](std::stop_token) -> Result<Picks> { return Scan(store); }, QString(), QString());
}

void ReplacementsController::choose(const QString& slot, const QUrl& file) {
    const ReplacementSlot* found = settings::FindReplacementSlot(slot.toStdString());
    if (found == nullptr) return;
    const std::filesystem::path source = ToPath(file.toLocalFile());
    const QString status =
        found->kind == ReplacementKind::kCursor ? tr("%1 cursor set to %2") : tr("%1 sound set to %2");
    Run(
        [store = store_, found, source](std::stop_token) -> Result<Picks> {
            NIGHTCAP_TRY_VOID(InstallReplacement(store, *found, source));
            return Scan(store);
        },
        status.arg(ToQString(found->label), ToQString(source.filename())), KindName(*found));
}

void ReplacementsController::reset(const QString& slot) {
    const ReplacementSlot* found = settings::FindReplacementSlot(slot.toStdString());
    if (found == nullptr) return;
    const QString status = found->kind == ReplacementKind::kCursor ? tr("%1 cursor set back to Roblox's")
                                                                   : tr("%1 sound set back to Roblox's");
    Run(
        [store = store_, found](std::stop_token) -> Result<Picks> {
            NIGHTCAP_TRY_VOID(RemoveReplacement(store, *found));
            return Scan(store);
        },
        status.arg(ToQString(found->label)), KindName(*found));
}

void ReplacementsController::resetAll(const QString& kind) {
    const QString status =
        kind == QStringLiteral("cursor") ? tr("Cursors set back to Roblox's") : tr("Sounds set back to Roblox's");
    Run(
        [store = store_, kind](std::stop_token) -> Result<Picks> {
            for (const ReplacementSlot& slot : settings::ReplacementSlots()) {
                if (KindName(slot) != kind || !CurrentReplacement(store, slot)) continue;
                NIGHTCAP_TRY_VOID(RemoveReplacement(store, slot));
            }
            return Scan(store);
        },
        status, kind);
}

QString ReplacementsController::folder() const { return ToQString(store_); }

void ReplacementsController::dismiss() {
    error_.clear();
    error_kind_.clear();
    emit changed();
}

}
