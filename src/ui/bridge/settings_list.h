// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

#include <vector>

#include "bridge/setting_item.h"

namespace nightcap::ui {

class SettingsList : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the config controller")

public:
    enum Role { ItemRole = Qt::UserRole + 1, KeyRole, LabelRole, ValueRole, ActiveRole, ConflictRole, ChangedRole };

    explicit SettingsList(QObject* parent = nullptr);

    void Fill(std::vector<SettingItem*> items);
    int RowOf(const SettingItem* item) const;
    void Changed(const SettingItem* item, const QList<int>& roles);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    std::vector<SettingItem*> items_;
};

}
