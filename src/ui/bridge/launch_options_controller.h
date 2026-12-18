// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

namespace nightcap::ui {

class LaunchOptionsController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    // Wrappers the card offers, those installed only.
    Q_PROPERTY(QStringList tools READ tools CONSTANT)

public:
    explicit LaunchOptionsController(QObject* parent = nullptr);

    QStringList tools() const { return tools_; }

    // {command, error, present}: the command the game starts with, why it can't, and the offered tools it uses.
    Q_INVOKABLE QVariantMap describe(const QString& wrapper, const QString& environment) const;
    Q_INVOKABLE QString withTool(const QString& wrapper, const QString& tool, bool on) const;
    // {present, width, height, outputWidth, outputHeight, scaler, fullscreen}
    Q_INVOKABLE QVariantMap gamescope(const QString& wrapper) const;
    Q_INVOKABLE QString withGamescope(const QString& wrapper, const QVariantMap& options) const;

    Q_INVOKABLE QVariantList variables(const QString& text) const;
    Q_INVOKABLE QString problems(const QString& text) const;
    // Index -1 adds the variable, or replaces one with the same name.
    Q_INVOKABLE QString withVariable(const QString& text, int index, const QString& name, const QString& value,
                                     bool enabled) const;
    Q_INVOKABLE QString withoutVariable(const QString& text, int index) const;
    Q_INVOKABLE QString checkName(const QString& name) const;
    Q_INVOKABLE bool managed(const QString& name) const;

private:
    QStringList tools_;
};

}
