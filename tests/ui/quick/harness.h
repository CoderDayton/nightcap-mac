// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QStringList>

#include <memory>

#include "bridge/backend.h"
#include "support/scratch_dir.h"

namespace nightcap::ui::testing {

class Harness : public QObject {
  Q_OBJECT
  Q_PROPERTY(nightcap::ui::Backend* backend READ backend CONSTANT)
  Q_PROPERTY(QStringList warnings READ warnings NOTIFY warningsChanged)

 public:
  explicit Harness(QQmlEngine* engine);
  ~Harness() override;

  Backend* backend() const { return backend_.get(); }
  QStringList warnings() const { return warnings_; }

  Q_INVOKABLE nightcap::ui::SettingItem* item(const QString& key) const;
  Q_INVOKABLE nightcap::ui::SettingItem* first(int kind) const;
  Q_INVOKABLE nightcap::ui::SettingItem* inactive() const;
  Q_INVOKABLE QStringList unnamed(QQuickItem* root) const;
  Q_INVOKABLE QString nameOf(QQuickItem* item) const;
  Q_INVOKABLE void settle() const;

 signals:
  void warningsChanged();

 private:
  void Note(const QList<QQmlError>& errors);

  test_support::ScratchDir scratch_;
  std::unique_ptr<Backend> backend_;
  QStringList warnings_;
};

class Setup : public QObject {
  Q_OBJECT

 public slots:
  void qmlEngineAvailable(QQmlEngine* engine);
};

}
