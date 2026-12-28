// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/search_index.h"

#include <algorithm>

#include "bridge/value_convert.h"
#include "nightcap/settings/fflags/catalogue.h"
#include "nightcap/settings/layout.h"

namespace nightcap::ui {
namespace {

int Score(const QString& title, const QString& text, const QStringList& words) {
    int score = 0;
    for (const QString& word : words) {
        if (title.startsWith(word)) {
            score += 4;
        } else if (title.contains(word)) {
            score += 3;
        } else if (text.contains(word)) {
            score += 1;
        } else {
            return 0;
        }
    }
    return score;
}

}

SearchIndex::SearchIndex(QObject* parent, bool appimage)
    : QObject(parent), results_({"title", "detail", "where", "page", "card", "key", "pageIcon"}, this) {
    int page_index = 0;
    int flags_page = 0;
    QString flags_icon;
    for (const settings::Page& page : settings::Layout()) {
        const QString icon = ToQString(page.icon);
        if (page.kind == settings::PageKind::kFlags) {
            flags_page = page_index;
            flags_icon = icon;
        }
        for (const settings::Group& group : page.groups) {
            const QString where = QStringLiteral("%1 · %2").arg(ToQString(page.title), ToQString(group.title));
            if (!group.switch_key.empty()) {
                Add({ToQString(group.title),
                     ToQString(group.description),
                     ToQString(page.title),
                     page_index,
                     ToQString(group.id),
                     ToQString(group.switch_key),
                     icon,
                     {},
                     {},
                     group.side},
                    QString());
            }
            for (const settings::Row& row : group.rows) {
                if (row.appimage_only && !appimage) continue;
                const settings::Setting* first = row.keys.empty() ? nullptr : settings::FindSetting(row.keys.front());
                if (first == nullptr) continue;
                QString extra = ToQString(row.hint);
                for (std::string_view key : row.keys) {
                    const settings::Setting* setting = settings::FindSetting(key);
                    if (setting == nullptr) continue;
                    extra += QLatin1Char(' ') + ToQString(setting->label) + QLatin1Char(' ') + ToQString(setting->key);
                    for (const settings::Choice& choice : setting->choices)
                        extra += QLatin1Char(' ') + ToQString(choice.label);
                }
                Add({row.label.empty() ? ToQString(first->label) : ToQString(row.label),
                     ToQString(first->help),
                     where,
                     page_index,
                     ToQString(group.id),
                     ToQString(first->key),
                     icon,
                     {},
                     {},
                     group.side == settings::Side::kBoth ? row.side : group.side},
                    extra);
            }
        }
        ++page_index;
    }
    for (const settings::CatalogFlag& flag : settings::FlagCatalogue()) {
        QString names;
        for (std::string_view name : flag.names) names += QLatin1Char(' ') + ToQString(name);
        Add({ToQString(flag.summary),
             ToQString(flag.details),
             tr("FFlags"),
             flags_page,
             QString(),
             ToQString(flag.name()),
             flags_icon,
             {},
             {}},
            names);
    }
}

void SearchIndex::Add(Entry entry, const QString& extra) {
    entry.title_lower = entry.title.toLower();
    entry.text_lower = (entry.detail + QLatin1Char(' ') + entry.where + QLatin1Char(' ') + extra).toLower();
    entries_.push_back(std::move(entry));
}

void SearchIndex::setQuery(const QString& query) {
    if (query_ == query) return;
    query_ = query;
    emit queryChanged();
    Run();
}

void SearchIndex::setPages(const QList<int>& pages) {
    if (pages_ == pages) return;
    pages_ = pages;
    emit pagesChanged();
    Run();
}

void SearchIndex::setStudio(bool studio) {
    if (studio_ == studio) return;
    studio_ = studio;
    emit studioChanged();
    Run();
}

void SearchIndex::Run() {
    const QStringList words = query_.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    std::vector<std::pair<int, const Entry*>> hits;
    if (!words.isEmpty()) {
        for (const Entry& entry : entries_) {
            if (!pages_.isEmpty() && !pages_.contains(entry.page)) continue;
            if (entry.side == (studio_ ? settings::Side::kPlayer : settings::Side::kStudio)) continue;
            if (const int score = Score(entry.title_lower, entry.text_lower, words); score > 0)
                hits.emplace_back(score, &entry);
        }
    }
    std::ranges::stable_sort(hits, std::greater<>(), &std::pair<int, const Entry*>::first);
    if (const int total = static_cast<int>(hits.size()); total != total_) {
        total_ = total;
        emit totalChanged();
    }
    if (hits.size() > kMaximumResults) hits.resize(kMaximumResults);
    QList<QVariantList> records;
    for (const auto& [score, entry] : hits) {
        records.append({entry->title, entry->detail, entry->where, entry->page, entry->card, entry->key, entry->icon});
    }
    results_.Replace(std::move(records));
}

}
