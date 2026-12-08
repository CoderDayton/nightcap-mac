// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/record_list.h"

namespace nightcap::ui {

RecordList::RecordList(QList<QByteArray> roles, QObject* parent)
    : QAbstractListModel(parent), roles_(std::move(roles)) {}

void RecordList::Append(QVariantList record) {
    record.resize(roles_.size());
    beginInsertRows(QModelIndex(), count(), count());
    records_.append(std::move(record));
    endInsertRows();
    emit countChanged();
}

void RecordList::Replace(QList<QVariantList> records) {
    for (QVariantList& record : records) record.resize(roles_.size());
    beginResetModel();
    records_ = std::move(records);
    endResetModel();
    emit countChanged();
}

void RecordList::Sync(QList<QVariantList> records, const QByteArray& key_role) {
    const qsizetype key = roles_.indexOf(key_role);
    bool same = key >= 0 && records.size() == records_.size();
    for (qsizetype row = 0; same && row < records.size(); ++row) {
        records[row].resize(roles_.size());
        same = records[row][key] == records_[row][key];
    }
    if (!same) return Replace(std::move(records));
    for (int row = 0; row < count(); ++row) {
        QList<int> changed;
        for (int column = 0; column < roles_.size(); ++column) {
            if (records[row][column] != records_[row][column]) changed.append(Qt::UserRole + 1 + column);
        }
        if (changed.isEmpty()) continue;
        records_[row] = std::move(records[row]);
        emit dataChanged(index(row), index(row), changed);
    }
}

void RecordList::Set(int row, const QByteArray& role, const QVariant& value) {
    const qsizetype column = roles_.indexOf(role);
    if (row < 0 || row >= count() || column < 0 || records_[row][column] == value) return;
    records_[row][column] = value;
    emit dataChanged(index(row), index(row), {Qt::UserRole + 1 + static_cast<int>(column)});
}

int RecordList::Find(const QByteArray& role, const QVariant& value) const {
    const qsizetype column = roles_.indexOf(role);
    if (column < 0) return -1;
    for (int row = 0; row < count(); ++row) {
        if (records_[row][column] == value) return row;
    }
    return -1;
}

QVariant RecordList::value(int row, const QString& role) const {
    const qsizetype column = roles_.indexOf(role.toUtf8());
    if (row < 0 || row >= count() || column < 0) return {};
    return records_[row][column];
}

int RecordList::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant RecordList::data(const QModelIndex& index, int role) const {
    const int column = role - Qt::UserRole - 1;
    if (!index.isValid() || index.row() < 0 || index.row() >= count() || column < 0 || column >= roles_.size()) {
        return {};
    }
    return records_[index.row()][column];
}

QHash<int, QByteArray> RecordList::roleNames() const {
    QHash<int, QByteArray> names;
    for (int column = 0; column < roles_.size(); ++column) names.insert(Qt::UserRole + 1 + column, roles_[column]);
    return names;
}

}
