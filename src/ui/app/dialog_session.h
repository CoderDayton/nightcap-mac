// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include "app/dialog_state.h"
#include "bridge/desktop.h"

namespace nightcap::ui {

class DialogSession : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QString heading READ heading NOTIFY changed)
    Q_PROPERTY(QString body READ body NOTIFY changed)
    Q_PROPERTY(QString details READ details NOTIFY changed)
    Q_PROPERTY(bool hasLogFolder READ hasLogFolder NOTIFY changed)
    Q_PROPERTY(int percent READ percent NOTIFY changed)
    Q_PROPERTY(QStringList buttons READ buttons NOTIFY changed)
    Q_PROPERTY(bool copied READ copied NOTIFY copiedChanged)

public:
    explicit DialogSession(const Arguments& arguments, QObject* parent = nullptr);

    Desktop& desktop() { return desktop_; }
    const DialogState& state() const { return state_; }

    QString heading() const;
    QString body() const;
    QString details() const;
    bool hasLogFolder() const;
    int percent() const { return state_.percent(); }
    QStringList buttons() const;
    bool copied() const { return copied_; }

    void Start();
    void OnPacket(char kind, const QByteArray& payload);
    void OnClosed();

    Q_INVOKABLE void copyDetails();
    Q_INVOKABLE void openLogFolder();
    Q_INVOKABLE void close();
    Q_INVOKABLE void choose(int button);

signals:
    void changed();
    void copiedChanged();
    void show();
    void hide();
    void finished(int code);

private:
    void Apply(DialogEffect effect);
    QString Paragraph(bool first) const;
    void Finish(int code = kExitOk);

    DialogState state_;
    Desktop desktop_;
    bool copied_ = false;
    bool closing_ = false;
    bool finished_ = false;
};

}
