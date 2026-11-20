// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/settings_list.h"

#include <algorithm>

namespace nightcap::ui {

SettingsList::SettingsList(QObject* parent) : QAbstractListModel(parent) {}

void SettingsList::Fill(std::vector<SettingItem*> items) {
  beginResetModel();
  items_ = std::move(items);
  endResetModel();
}

int SettingsList::RowOf(const SettingItem* item) const {
  const auto found = std::ranges::find(items_, item);
  return found == items_.end() ? -1 : static_cast<int>(found - items_.begin());
}

void SettingsList::Changed(const SettingItem* item, const QList<int>& roles) {
  const int row = RowOf(item);
  if (row >= 0) emit dataChanged(index(row), index(row), roles);
}

int SettingsList::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(items_.size());
}

QVariant SettingsList::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) return {};
  SettingItem* item = items_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case ItemRole:
      return QVariant::fromValue(item);
    case KeyRole:
      return item->key();
    case Qt::DisplayRole:
    case LabelRole:
      return item->label();
    case ValueRole:
      return item->value();
    case ActiveRole:
      return item->active();
    case ConflictRole:
      return item->conflict();
    case ChangedRole:
      return item->changed();
    default:
      return {};
  }
}

QHash<int, QByteArray> SettingsList::roleNames() const {
  return {{ItemRole, "item"},     {KeyRole, "key"},           {LabelRole, "label"},    {ValueRole, "value"},
          {ActiveRole, "active"}, {ConflictRole, "conflict"}, {ChangedRole, "changed"}};
}

}
