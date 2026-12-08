// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QProcess;

namespace nightcap::ui {

struct NameFilter {
    QString name;
    QStringList patterns;
};

struct PickRequest {
    QString title;
    QStringList name_filters;
    bool folder = false;
};

enum class FallbackPicker { kKdialog, kZenity, kQt };

// "Fonts (*.ttf *.otf)" -> {"Fonts", {"*.ttf", "*.otf"}}; a bare pattern list names itself.
NameFilter ParseNameFilter(const QString& filter);
QStringList KdialogArguments(const PickRequest& request, const QString& start_folder);
QStringList ZenityArguments(const PickRequest& request);
// Used only when the portal offers no file chooser.
FallbackPicker FallbackFor(const QString& desktop, bool has_kdialog, bool has_zenity);

// The system's file picker, as Qt's FileDialog is used in QML: the portal's chooser when one is
// running (so a picker the user chose is honoured), else kdialog or zenity, else Qt's own.
class SystemFileDialog : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString title MEMBER title_)
    Q_PROPERTY(QStringList nameFilters MEMBER name_filters_)
    Q_PROPERTY(bool selectFolder MEMBER select_folder_)
    Q_PROPERTY(QUrl selectedFile READ selectedFile NOTIFY accepted)

public:
    explicit SystemFileDialog(QObject* parent = nullptr);
    ~SystemFileDialog() override;

    QUrl selectedFile() const { return selected_; }
    Q_INVOKABLE void open();

signals:
    void accepted();
    void rejected();

private slots:
    void portalResponse(uint response, const QVariantMap& results);

private:
    PickRequest Request() const;
    bool OpenPortal();
    void OpenFallback();
    void OpenQtPicker();
    void Finish(const QUrl& selected);

    QString title_;
    QStringList name_filters_;
    bool select_folder_ = false;
    QUrl selected_;
    QString request_path_;
    QPointer<QProcess> process_;
    bool open_ = false;
};

}  // namespace nightcap::ui
