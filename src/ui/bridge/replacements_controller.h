// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

#include "bridge/worker.h"

namespace nightcap::ui {

// The cursors and character sounds the player picked in place of Roblox's.
// `cursors` and `sounds` hold one map per slot: id, label, custom, name, file.
// `errorKind` is "cursor" or "sound", so each card shows only its own error.
class ReplacementsController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QVariantList cursors READ cursors NOTIFY changed)
    Q_PROPERTY(QVariantList sounds READ sounds NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString errorKind READ errorKind NOTIFY changed)
    Q_PROPERTY(QString folder READ folder CONSTANT)

public:
    ReplacementsController(std::filesystem::path store, Worker* worker, QObject* parent = nullptr);

    QVariantList cursors() const;
    QVariantList sounds() const;
    bool busy() const { return busy_; }
    QString error() const { return error_; }
    QString errorKind() const { return error_kind_; }
    QString folder() const;

    Q_INVOKABLE void load();
    Q_INVOKABLE void choose(const QString& slot, const QUrl& file);
    Q_INVOKABLE void reset(const QString& slot);
    // `kind` is "cursor" or "sound".
    Q_INVOKABLE void resetAll(const QString& kind);
    Q_INVOKABLE void dismiss();

signals:
    void changed();
    void applied(const QString& status);

private:
    using Picks = std::vector<std::optional<std::filesystem::path>>;

    template <typename Work>
    void Run(Work work, QString status, QString kind);
    template <typename Work>
    void Start(Work work, QString status, QString kind);
    QVariantList Slots(bool cursors) const;

    std::filesystem::path store_;
    Worker* worker_;
    Picks picks_;
    bool busy_ = false;
    QString error_;
    QString error_kind_;
    // Picks made while another runs, in order; none is dropped.
    std::vector<std::function<void()>> waiting_;
};

}
