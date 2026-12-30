// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include "nightcap/settings/schema.h"

namespace nightcap::ui {

class ConfigController;

class SettingItem : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the config controller")
    Q_PROPERTY(QString key READ key CONSTANT)
    Q_PROPERTY(Kind kind READ kind CONSTANT)
    Q_PROPERTY(QString label READ label CONSTANT)
    Q_PROPERTY(QString help READ help CONSTANT)
    Q_PROPERTY(QString tip READ tip CONSTANT)
    // A toggle, or a choice of exactly on and off: drawn as an Off | On pair.
    Q_PROPERTY(bool switchable READ switchable CONSTANT)
    Q_PROPERTY(QString inactiveReason READ inactiveReason CONSTANT)
    Q_PROPERTY(QString fileFilter READ fileFilter CONSTANT)
    // For a file or picture: whether the chosen file is there now.
    Q_PROPERTY(bool present READ present NOTIFY valueChanged)
    Q_PROPERTY(qint64 minimum READ minimum CONSTANT)
    Q_PROPERTY(qint64 maximum READ maximum CONSTANT)
    Q_PROPERTY(qint64 step READ step CONSTANT)
    Q_PROPERTY(QVariantList choices READ choices NOTIFY choicesChanged)
    Q_PROPERTY(QVariant value READ value NOTIFY valueChanged)
    Q_PROPERTY(QString choice READ choice NOTIFY valueChanged)
    Q_PROPERTY(qint64 number READ number NOTIFY valueChanged)
    Q_PROPERTY(QString keyLabel READ keyLabel NOTIFY valueChanged)
    Q_PROPERTY(bool changed READ changed NOTIFY valueChanged)
    Q_PROPERTY(bool active READ active NOTIFY stateChanged)
    Q_PROPERTY(QString conflict READ conflict NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    enum Kind {
        Toggle,
        Segmented,
        Combo,
        FrameRate,
        Number,
        Text,
        Secret,
        File,
        Device,
        HostPort,
        Action,
        ChoiceOrFile,
        Slider,
        PresetSlider,
        Picture,
        KeyBind
    };
    Q_ENUM(Kind)

    SettingItem(const settings::Setting& setting, ConfigController* controller);

    const settings::Setting& setting() const { return setting_; }
    QString key() const;
    Kind kind() const { return kind_; }
    QString label() const;
    QString help() const;
    QString tip() const;
    bool switchable() const;
    QString inactiveReason() const;
    QString fileFilter() const;
    bool present() const;
    qint64 minimum() const { return setting_.floor > 0 ? setting_.floor : setting_.minimum; }
    qint64 maximum() const { return setting_.maximum; }
    qint64 step() const { return setting_.step; }
    QVariantList choices() const;
    QVariant value() const;
    QString choice() const;
    qint64 number() const;
    QString keyLabel() const;
    bool changed() const;
    bool active() const;
    QString conflict() const;
    QString error() const { return error_; }

    void SetDeviceChoices(QVariantList choices);
    // A word shown after a choice's label, by choice value: "not installed".
    void SetChoiceNotes(QVariantMap notes);
    // Why a choice can't be picked, and what to say when it is; empty for neither.
    void SetChoiceState(const QString& value, const QString& blocked, const QString& notice);
    void SetError(const QString& error);
    void NotifyValue();
    void NotifyState();

    Q_INVOKABLE bool set(const QVariant& value);
    Q_INVOKABLE bool choose(const QString& choice);
    Q_INVOKABLE bool setNumber(qint64 number);
    Q_INVOKABLE bool recordKey(quint32 native_scan_code);
    Q_INVOKABLE bool recordButton(int button);
    Q_INVOKABLE void reset();
    Q_INVOKABLE void trigger();
    Q_INVOKABLE void dismissError();
    Q_INVOKABLE QString check(const QVariant& value) const;

signals:
    void choicesChanged();
    void valueChanged();
    void stateChanged();
    void errorChanged();
    void flushRequested();

private:
    const settings::Setting& setting_;
    ConfigController* controller_;
    Kind kind_;
    QVariantList device_choices_;
    qint64 custom_rate_ = settings::kDefaultCustomFrameRate;
    QVariantMap choice_notes_;
    QVariantMap choice_blocks_;
    QVariantMap choice_notices_;
    // Custom picked, before a file is, or on a preset slider: shows the file
    // field or slider until a preset is picked; saves nothing by itself.
    bool custom_pending_ = false;
    QString error_;
};

}
