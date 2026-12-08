// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <optional>

#include "bridge/record_list.h"
#include "bridge/worker.h"
#include "nightcap/settings/fflags/catalogue.h"
#include "nightcap/settings/fflags/editor.h"
#include "nightcap/settings/fflags/preset.h"
#include "nightcap/settings/fflags/search.h"

namespace nightcap::ui {

class FFlagsController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
    Q_PROPERTY(QString textFault READ textFault NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool changedOnDisk READ changedOnDisk NOTIFY changed)
    Q_PROPERTY(QStringList presets READ presets NOTIFY changed)
    Q_PROPERTY(QVariantList presetChoices READ presetChoices NOTIFY changed)
    Q_PROPERTY(QString preset READ preset NOTIFY changed)
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(QString summary READ summary NOTIFY changed)
    Q_PROPERTY(nightcap::ui::RecordList* flags READ flags CONSTANT)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY viewChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY viewChanged)
    Q_PROPERTY(bool narrowed READ narrowed NOTIFY viewChanged)
    Q_PROPERTY(QString ownSection READ ownSection CONSTANT)
    Q_PROPERTY(bool ownShown READ ownShown NOTIFY ownShownChanged)

public:
    FFlagsController(settings::FFlagsFiles files, Worker* worker, QObject* parent = nullptr);

    bool ready() const { return editor_.has_value(); }
    bool busy() const { return busy_; }
    QString problem() const { return problem_; }
    QString textFault() const;
    QString error() const { return error_; }
    bool changedOnDisk() const { return changed_on_disk_; }
    QStringList presets() const;
    QVariantList presetChoices() const;
    QString preset() const;
    bool dirty() const { return editor_ && editor_->IsDirty(); }
    QString summary() const;
    RecordList* flags() { return &flags_; }
    QString query() const { return query_; }
    QString filter() const { return filter_; }
    bool narrowed() const;
    QString ownSection() const;
    bool ownShown() const { return own_shown_; }
    void setQuery(const QString& query);
    void setFilter(const QString& filter);
    const settings::FFlagsEditor* editor() const { return editor_ ? &*editor_ : nullptr; }

    void OnFilesChanged();

    Q_INVOKABLE void load();
    Q_INVOKABLE void save();
    Q_INVOKABLE void discard();
    Q_INVOKABLE void dismiss();

    Q_INVOKABLE QString suggestName(const QString& base) const;
    Q_INVOKABLE QString nameProblem(const QString& name, bool renaming) const;
    Q_INVOKABLE bool create(const QString& name);
    Q_INVOKABLE bool rename(const QString& name);
    Q_INVOKABLE bool duplicate(const QString& name);
    Q_INVOKABLE bool removePreset();
    Q_INVOKABLE bool choose(const QString& name);

    Q_INVOKABLE bool setOn(const QString& key, bool on);
    Q_INVOKABLE bool setLevel(const QString& key, int level);
    Q_INVOKABLE bool setNumber(const QString& key, qint64 number);
    Q_INVOKABLE bool setValue(const QString& key, const QString& json);
    Q_INVOKABLE bool removeFlag(const QString& key);

    Q_INVOKABLE QString text() const;
    Q_INVOKABLE QVariantMap applyText(const QString& text);

signals:
    void changed();
    void viewChanged();
    void ownShownChanged();
    void saved(const QString& status);

private:
    struct Saved {
        settings::FFlagsEditor editor;
        Result<runtime::CommitOutcome> outcome;
    };

    bool Done(const settings::PresetResult& result);
    bool Present(const std::string& key) const;
    void Rebuild();

    settings::FFlagsFiles files_;
    Worker* worker_;
    std::optional<settings::FFlagsEditor> editor_;
    RecordList flags_;
    bool busy_ = false;
    bool checking_ = false;
    bool changed_on_disk_ = false;
    bool own_shown_ = false;
    QString problem_;
    QString error_;
    QString query_;
    QString filter_ = QStringLiteral("all");
};

}
