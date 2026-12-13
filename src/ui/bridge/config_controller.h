// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "bridge/setting_item.h"
#include "bridge/settings_list.h"
#include "nightcap/settings/config_editor.h"

namespace nightcap::ui {

class ConfigController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(bool ready READ ready CONSTANT)
    Q_PROPERTY(QString problem READ problem CONSTANT)
    Q_PROPERTY(QString file READ file CONSTANT)
    Q_PROPERTY(QString notice READ notice CONSTANT)
    Q_PROPERTY(nightcap::ui::SettingsList* settings READ settings CONSTANT)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(int statusSerial READ statusSerial NOTIFY statusChanged)

public:
    explicit ConfigController(settings::ConfigEditorOptions options, QObject* parent = nullptr);

    bool ready() const { return editor_.has_value(); }
    QString problem() const { return problem_; }
    QString file() const { return file_; }
    QString notice() const { return notice_; }
    SettingsList* settings() { return &list_; }
    bool canUndo() const { return editor_ && editor_->CanUndo(); }
    bool canRedo() const { return editor_ && editor_->CanRedo(); }
    QString status() const { return status_; }
    int statusSerial() const { return status_serial_; }

    const settings::ConfigEditor* editor() const { return editor_ ? &*editor_ : nullptr; }
    SettingItem* Find(std::string_view key) const;
    bool Set(SettingItem& item, const settings::Value& value);
    bool Reset(SettingItem& item);
    // The theme's values for look keys left unset; shows them without saving anything. The keys this moves
    // signal valueChanged but are not in `saved`, which lists only what reached the file.
    void SetThemeDefaults(settings::ConfigEditor::ThemeDefaults defaults);
    void Trigger(const QString& key) { emit actionRequested(key); }

    Q_INVOKABLE nightcap::ui::SettingItem* item(const QString& key) const;
    Q_INVOKABLE bool undo();
    Q_INVOKABLE bool redo();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void flush();
    Q_INVOKABLE void clearStatus();

signals:
    void historyChanged();
    void statusChanged();
    void flushRequested();
    void actionRequested(const QString& key);
    void saved(const QStringList& keys, bool needsRestart);
    void refreshed(const QStringList& keys);

private:
    QStringList Apply(const settings::ChangeSet& changes);
    bool Finish(SettingItem* item, const Result<settings::ChangeSet>& result, const QString& status);
    void SetStatus(const QString& status);

    std::optional<settings::ConfigEditor> editor_;
    QString problem_;
    QString file_;
    QString notice_;
    std::vector<SettingItem*> items_;
    std::map<std::string_view, SettingItem*> by_key_;
    SettingsList list_;
    QString status_;
    int status_serial_ = 0;
};

}
