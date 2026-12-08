// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QList>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

namespace nightcap::ui {

class RecordList : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    RecordList(QList<QByteArray> roles, QObject* parent = nullptr);

    int count() const { return static_cast<int>(records_.size()); }
    const QVariantList& at(int row) const { return records_[row]; }

    void Append(QVariantList record);
    void Replace(QList<QVariantList> records);
    void Sync(QList<QVariantList> records, const QByteArray& key_role);
    void Set(int row, const QByteArray& role, const QVariant& value);
    int Find(const QByteArray& role, const QVariant& value) const;

    Q_INVOKABLE QVariant value(int row, const QString& role) const;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();

private:
    QList<QByteArray> roles_;
    QList<QVariantList> records_;
};

}
