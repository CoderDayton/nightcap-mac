// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/config_controller.h"

#include <QSet>

#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

QString FirstRunNotice(const settings::OpenReport& report) {
    switch (report.first_run) {
    case settings::FirstRun::kImported: return ConfigController::tr("Your Nightcap 0.x settings were copied over.");
    case settings::FirstRun::kSkipped:
        return ConfigController::tr("Your Nightcap 0.x settings were not copied: %1").arg(ToQString(report.reason));
    case settings::FirstRun::kCreated:
    case settings::FirstRun::kExisting: break;
    }
    return QString();
}

}

ConfigController::ConfigController(settings::ConfigEditorOptions options, QObject* parent)
    : QObject(parent), file_(ToQString(options.config_file)), list_(this) {
    Result<settings::ConfigEditor> opened = settings::ConfigEditor::Open(std::move(options));
    if (opened) {
        editor_.emplace(std::move(*opened));
        notice_ = FirstRunNotice(editor_->open_report());
    } else {
        problem_ = ToQString(opened.error().message);
    }
    for (const settings::Setting& setting : settings::Catalogue()) {
        auto* item = new SettingItem(setting, this);
        items_.push_back(item);
        by_key_.emplace(setting.key, item);
    }
    list_.Fill(items_);
}

SettingItem* ConfigController::Find(std::string_view key) const {
    const auto found = by_key_.find(key);
    return found == by_key_.end() ? nullptr : found->second;
}

SettingItem* ConfigController::item(const QString& key) const { return Find(key.toStdString()); }

void ConfigController::SetVrrUnavailable(bool unavailable) {
    if (editor_) Apply(editor_->SetVrrUnavailable(unavailable));
}

QStringList ConfigController::Apply(const settings::ChangeSet& changes) {
    QSet<SettingItem*> touched;
    const auto notify = [&](const std::vector<std::string>& keys, void (SettingItem::*signal)(), QList<int> roles) {
        for (const std::string& key : keys) {
            SettingItem* item = Find(key);
            if (item == nullptr) continue;
            (item->*signal)();
            list_.Changed(item, roles);
            touched.insert(item);
        }
    };
    notify(changes.values, &SettingItem::NotifyValue, {SettingsList::ValueRole, SettingsList::ChangedRole});
    notify(changes.enabled, &SettingItem::NotifyState, {SettingsList::ActiveRole});
    notify(changes.conflicts, &SettingItem::NotifyState, {SettingsList::ConflictRole});
    QStringList keys;
    for (const SettingItem* item : std::as_const(touched)) keys.append(item->key());
    keys.sort();
    emit historyChanged();
    return keys;
}

bool ConfigController::Finish(SettingItem* item, const Result<settings::ChangeSet>& result, const QString& status) {
    if (!result) {
        if (item != nullptr) item->SetError(ToQString(result.error().message));
        return false;
    }
    if (item != nullptr) item->SetError(QString());
    const QStringList keys = Apply(*result);
    if (result->values.empty()) return true;
    SetStatus(status);
    emit saved(keys, result->needs_restart);
    return true;
}

bool ConfigController::Set(SettingItem& item, const settings::Value& value) {
    if (!editor_) return false;
    const Result<settings::ChangeSet> result = editor_->Set(item.setting().key, value);
    const QString shown = DisplayText(item.setting(), value);
    return Finish(&item, result,
                  shown.isEmpty() ? tr("%1 changed").arg(item.label()) : tr("%1 set to %2").arg(item.label(), shown));
}

bool ConfigController::Reset(SettingItem& item) {
    if (!editor_) return false;
    return Finish(&item, editor_->Reset(item.setting().key), tr("%1 reset to its default").arg(item.label()));
}

bool ConfigController::SetMany(std::span<const std::pair<std::string_view, settings::Value>> values,
                               const QString& status) {
    if (!editor_) return false;
    const Result<settings::ChangeSet> result = editor_->SetMany(values);
    if (!result) {
        SetStatus(ToQString(result.error().message));
        return false;
    }
    return Finish(nullptr, result, status);
}

void ConfigController::flush() {
    emit flushRequested();
    for (SettingItem* item : items_) emit item->flushRequested();
}

bool ConfigController::undo() {
    flush();
    if (!canUndo()) return false;
    return Finish(nullptr, editor_->Undo(), tr("Change undone"));
}

bool ConfigController::redo() {
    flush();
    if (!canRedo()) return false;
    return Finish(nullptr, editor_->Redo(), tr("Change redone"));
}

void ConfigController::refresh() {
    if (!editor_) return;
    const Result<settings::ChangeSet> result = editor_->Refresh();
    if (!result) {
        SetStatus(tr("Cannot re-read config.yaml: %1").arg(ToQString(result.error().message)));
        return;
    }
    const QStringList keys = Apply(*result);
    if (keys.isEmpty()) return;
    SetStatus(tr("config.yaml changed on disk"));
    emit refreshed(keys);
}

void ConfigController::clearStatus() { SetStatus(QString()); }

void ConfigController::SetStatus(const QString& status) {
    status_ = status;
    ++status_serial_;
    emit statusChanged();
}

}
