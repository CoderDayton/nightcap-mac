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
    entry.insert(QStringLiteral("file"), custom ? QUrl::fromLocalFile(ToQString(**pick)) : QUrl());
    list.append(entry);
  }
  return list;
}

QVariantList ReplacementsController::cursors() const { return Slots(true); }
QVariantList ReplacementsController::sounds() const { return Slots(false); }

template <typename Work>
void ReplacementsController::Run(Work work, QString status, QString kind) {
  if (busy_) {
    waiting_.push_back([this, work = std::move(work), status, kind]() mutable { Run(std::move(work), status, kind); });
    return;
  }
  busy_ = true;
  error_.clear();
  error_kind_.clear();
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

void ReplacementsController::load() {
  Run([store = store_](std::stop_token) -> Result<Picks> { return Scan(store); }, QString(), QString());
}

void ReplacementsController::choose(const QString& slot, const QUrl& file) {
  const ReplacementSlot* found = settings::FindReplacementSlot(slot.toStdString());
  if (found == nullptr) return;
  const std::filesystem::path source = ToPath(file.toLocalFile());
  const QString status = found->kind == ReplacementKind::kCursor ? tr("%1 cursor set to %2")
                                                                 : tr("%1 sound set to %2");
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

void ReplacementsController::dismiss() {
  error_.clear();
  error_kind_.clear();
  emit changed();
}

}
