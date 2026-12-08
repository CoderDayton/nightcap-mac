// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "bridge/record_list.h"
#include "bridge/worker.h"
#include "nightcap/settings/sky.h"

namespace nightcap::ui {

class SkyController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(nightcap::ui::RecordList* tiles READ tiles CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool importing READ importing NOTIFY changed)
    Q_PROPERTY(QString progress READ progress NOTIFY changed)
    Q_PROPERTY(QString note READ note NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString libraryFolder READ libraryFolder CONSTANT)
    Q_PROPERTY(bool canUndoRemove READ canUndoRemove NOTIFY changed)

public:
    SkyController(settings::SkyPaths paths, Worker* worker, QObject* parent = nullptr);
    ~SkyController() override;

    RecordList* tiles() { return &tiles_; }
    bool busy() const { return busy_; }
    bool importing() const { return import_ != 0; }
    QString progress() const { return progress_; }
    QString note() const { return note_; }
    QString error() const { return error_; }
    QString libraryFolder() const;
    bool canUndoRemove() const { return !removed_.empty() && !busy_; }

    Q_INVOKABLE void load();
    Q_INVOKABLE void use(const QString& kind, const QString& name);
    Q_INVOKABLE void importFrom(const QUrl& source);
    Q_INVOKABLE void cancelImport();
    Q_INVOKABLE void remove(const QString& name);
    Q_INVOKABLE void undoRemove();
    Q_INVOKABLE void rename(const QString& name, const QString& to);
    Q_INVOKABLE void keepCustom();
    Q_INVOKABLE QString folderOf(const QString& name) const;
    Q_INVOKABLE void dismiss();

signals:
    void changed();
    void applied(const QString& status);

public:
    struct Snapshot {
        std::vector<std::string> library;
        settings::InstalledSky installed;
        std::set<std::string> previews;
        std::vector<std::string> needing;
        bool roblox_preview = false;
        std::string error;
    };

private:
    void Show(const Snapshot& snapshot);
    void Begin();
    void End(const QString& note, const QString& error, bool applied);
    void OnPreview(const QString& name, bool made);
    QUrl PreviewUrl(const std::string& name) const;

    settings::SkyPaths paths_;
    Worker* worker_;
    RecordList tiles_;
    std::unique_ptr<settings::PreviewGenerator> previews_;
    std::vector<std::string> shown_;
    bool busy_ = false;
    bool loading_ = false;
    Worker::Id import_ = 0;
    QString progress_;
    QString note_;
    QString error_;
    std::string removed_;
};

}
