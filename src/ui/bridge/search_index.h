// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <vector>

#include "bridge/record_list.h"

namespace nightcap::ui {

class SearchIndex : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(nightcap::ui::RecordList* results READ results CONSTANT)
    // Every match, before `results` is cut to kMaximumResults.
    Q_PROPERTY(int total READ total NOTIFY totalChanged)

public:
    static constexpr int kMaximumResults = 24;

    explicit SearchIndex(QObject* parent = nullptr, bool appimage = false);

    QString query() const { return query_; }
    void setQuery(const QString& query);
    RecordList* results() { return &results_; }
    int total() const { return total_; }

signals:
    void queryChanged();
    void totalChanged();

private:
    struct Entry {
        QString title;
        QString detail;
        QString where;
        int page = 0;
        QString card;
        QString key;
        QString icon;
        QString title_lower;
        QString text_lower;
    };

    void Add(Entry entry, const QString& extra);

    std::vector<Entry> entries_;
    RecordList results_;
    QString query_;
    int total_ = 0;
};

}
