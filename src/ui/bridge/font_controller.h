// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <optional>

#include "bridge/worker.h"
#include "nightcap/settings/font.h"

namespace nightcap::ui {

class FontController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool installed READ installed NOTIFY changed)
    Q_PROPERTY(QString family READ family NOTIFY changed)
    Q_PROPERTY(QUrl file READ file NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString folder READ folder CONSTANT)

public:
    FontController(std::filesystem::path font_dir, Worker* worker, QObject* parent = nullptr);

    bool installed() const { return current_.has_value(); }
    QString folder() const;
    QString family() const;
    QUrl file() const;
    bool busy() const { return busy_; }
    QString error() const { return error_; }

    Q_INVOKABLE void load();
    Q_INVOKABLE void choose(const QUrl& file);
    Q_INVOKABLE void remove();
    Q_INVOKABLE void dismiss();

signals:
    void changed();
    void applied(const QString& status);

private:
    using Outcome = Result<std::optional<settings::InstalledFont>>;

    template <typename Work>
    void Run(Work work, QString status);

    std::filesystem::path font_dir_;
    Worker* worker_;
    std::optional<settings::InstalledFont> current_;
    unsigned revision_ = 0;
    bool busy_ = false;
    QString error_;
};

}
