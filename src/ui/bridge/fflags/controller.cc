// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/fflags/controller.h"

#include <algorithm>

#include "bridge/value_convert.h"

namespace nightcap::ui {

FFlagsController::FFlagsController(settings::FFlagsFiles files, Worker* worker, QObject* parent)
    : QObject(parent),
      files_(std::move(files)),
      worker_(worker),
      flags_({"key", "section", "kind", "title", "subtitle", "levels", "level", "on", "number", "minimum", "maximum",
              "step", "value", "changed", "present"},
             this) {}

QString FFlagsController::textFault() const {
    if (!editor_ || !editor_->text_fault()) return QString();
    return tr("%1. Fix it as text.").arg(ToQString(editor_->text_fault()->message()));
}

QStringList FFlagsController::presets() const {
    QStringList names;
    if (editor_) {
        for (const settings::Preset& preset : editor_->staged().presets) names.append(ToQString(preset.name));
    }
    return names;
}

QVariantList FFlagsController::presetChoices() const {
    QVariantList choices;
    for (const QString& name : presets()) {
        choices.append(QVariantMap{{QStringLiteral("value"), name}, {QStringLiteral("label"), name}});
    }
    return choices;
}

QString FFlagsController::preset() const { return editor_ ? ToQString(editor_->staged().active) : QString(); }

QString FFlagsController::summary() const {
    if (!dirty()) return QString();
    const std::size_t count = editor_->ChangeCount();
    if (count == 1) return tr("1 unsaved change in “%1”").arg(preset());
    return tr("%1 unsaved changes in “%2”").arg(count).arg(preset());
}

void FFlagsController::setQuery(const QString& query) {
    if (query_ == query) return;
    query_ = query;
    emit viewChanged();
    Rebuild();
}

void FFlagsController::setFilter(const QString& filter) {
    if (filter_ == filter) return;
    filter_ = filter;
    emit viewChanged();
    Rebuild();
}

void FFlagsController::load() {
    if (busy_) return;
    busy_ = true;
    emit changed();
    worker_->Run(
        this, [files = files_](std::stop_token) { return settings::FFlagsEditor::Open(files); },
        [this](Result<settings::FFlagsEditor> opened) {
            busy_ = false;
            changed_on_disk_ = false;
            editor_.reset();
            if (opened) {
                editor_.emplace(std::move(*opened));
                problem_.clear();
            } else {
                problem_ = ToQString(opened.error().message);
            }
            Rebuild();
            emit changed();
        });
}

void FFlagsController::OnFilesChanged() {
    if (busy_ || checking_) return;
    if (!editor_) return load();
    checking_ = true;
    worker_->Run(
        this, [editor = *editor_](std::stop_token) { return editor.ChangedOnDisk(); },
        [this](Result<bool> moved) {
            checking_ = false;
            if (!moved.value_or(true) || busy_) return;
            if (!dirty()) return load();
            changed_on_disk_ = true;
            emit changed();
        },
        OnQuit::kCancel);
}

void FFlagsController::save() {
    if (busy_ || !dirty()) return;
    busy_ = true;
    error_.clear();
    emit changed();
    const QString name = preset();
    worker_->Run(
        this,
        [editor = *editor_](std::stop_token stop) mutable {
            Result<runtime::CommitOutcome> outcome = editor.Save(stop);
            return Saved{std::move(editor), std::move(outcome)};
        },
        [this, name](Saved saved_editor) {
            busy_ = false;
            const Result<runtime::CommitOutcome>& outcome = saved_editor.outcome;
            editor_.emplace(std::move(saved_editor.editor));
            if (!outcome) error_ = ToQString(outcome.error().message);
            Rebuild();
            emit changed();
            if (outcome && *outcome == runtime::CommitOutcome::kCommitted)
                emit saved(tr("Preset “%1” saved").arg(name));
        });
}

void FFlagsController::discard() {
    if (busy_ || !editor_) return;
    if (changed_on_disk_) return load();
    editor_->Discard();
    error_.clear();
    Rebuild();
    emit changed();
}

void FFlagsController::dismiss() {
    error_.clear();
    emit changed();
}

QString FFlagsController::suggestName(const QString& base) const {
    return editor_ ? ToQString(settings::UniquePresetName(editor_->staged(), base.toStdString())) : base;
}

QString FFlagsController::nameProblem(const QString& name, bool renaming) const {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) return tr("A preset needs a name.");
    if (!editor_) return QString();
    const settings::Preset* taken = editor_->staged().Find(trimmed.toStdString());
    if (taken == nullptr || (renaming && taken == editor_->staged().Find(editor_->staged().active))) return QString();
    return tr("There is already a preset called %1.").arg(trimmed);
}

bool FFlagsController::Done(const settings::PresetResult& result) {
    if (result) {
        error_.clear();
    } else {
        switch (result.error()) {
        case settings::PresetError::kEmptyName: error_ = tr("A name is needed."); break;
        case settings::PresetError::kNameTaken: error_ = tr("That name is already used."); break;
        case settings::PresetError::kActivePreset: error_ = tr("The preset in use cannot be deleted."); break;
        case settings::PresetError::kBadValue:
            error_ = tr("Roblox reads true, false, a whole number or text in quotes.");
            break;
        case settings::PresetError::kOutOfRange: error_ = tr("Integer flags go from -2147483648 to 2147483647."); break;
        case settings::PresetError::kNoSuchPreset:
        case settings::PresetError::kNoSuchFlag: error_ = tr("That is no longer in the list."); break;
        }
    }
    Rebuild();
    emit changed();
    return result.has_value();
}

bool FFlagsController::create(const QString& name) {
    if (busy_ || !editor_) return false;
    const std::string wanted = name.trimmed().toStdString();
    const settings::PresetResult made = editor_->Create(wanted);
    return Done(made ? editor_->Switch(wanted) : made);
}

bool FFlagsController::rename(const QString& name) {
    if (busy_ || !editor_) return false;
    return Done(editor_->Rename(editor_->staged().active, name.trimmed().toStdString()));
}

bool FFlagsController::duplicate(const QString& name) {
    if (busy_ || !editor_) return false;
    const std::string wanted = name.trimmed().toStdString();
    const settings::PresetResult made = editor_->Duplicate(editor_->staged().active, wanted);
    return Done(made ? editor_->Switch(wanted) : made);
}

bool FFlagsController::removePreset() {
    if (busy_ || !editor_ || editor_->staged().presets.size() < 2) return false;
    const std::string doomed = editor_->staged().active;
    for (const settings::Preset& other : editor_->staged().presets) {
        if (other.name == doomed) continue;
        const settings::PresetResult switched = editor_->Switch(other.name);
        return Done(switched ? editor_->Delete(doomed) : switched);
    }
    return false;
}

bool FFlagsController::choose(const QString& name) {
    if (busy_ || !editor_ || name == preset()) return false;
    return Done(editor_->Switch(name.toStdString()));
}

QString FFlagsController::text() const { return editor_ ? ToQString(editor_->Text()) : QString(); }

QVariantMap FFlagsController::applyText(const QString& text) {
    if (busy_ || !editor_) return {{QStringLiteral("ok"), false}, {QStringLiteral("message"), problem_}};
    const auto applied = editor_->ApplyText(text.toStdString());
    if (!applied) {
        const int line = static_cast<int>(applied.error().line);
        const int column = static_cast<int>(applied.error().column);
        const QString message = ToQString(applied.error().message());
        qsizetype position = 0;
        for (int passed = 1; passed < line; ++passed) {
            const qsizetype end = text.indexOf(QLatin1Char('\n'), position);
            position = end < 0 ? text.size() : end + 1;
            if (end < 0) break;
        }
        position = std::min(text.size(), position + std::max(0, column - 1));
        return {
            {QStringLiteral("ok"), false},
            {QStringLiteral("message"),
             line > 0 ? tr("Line %1, column %2: %3").arg(line).arg(column).arg(message) : message},
            {QStringLiteral("line"), line},
            {QStringLiteral("column"), column},
            {QStringLiteral("position"), position}};
    }
    Rebuild();
    emit changed();
    return {{QStringLiteral("ok"), true}};
}

}
