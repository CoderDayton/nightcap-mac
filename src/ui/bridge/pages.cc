// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/pages.h"

#include "bridge/value_convert.h"
#include "nightcap/settings/layout.h"

namespace nightcap::ui {
namespace {

QString KindName(settings::GroupKind kind) {
    switch (kind) {
    case settings::GroupKind::kSettings: return QStringLiteral("settings");
    case settings::GroupKind::kFont: return QStringLiteral("font");
    case settings::GroupKind::kCursors: return QStringLiteral("cursors");
    case settings::GroupKind::kSounds: return QStringLiteral("sounds");
    case settings::GroupKind::kPresence: return QStringLiteral("presence");
    case settings::GroupKind::kTemplates: return QStringLiteral("templates");
    case settings::GroupKind::kAudio: return QStringLiteral("audio");
    case settings::GroupKind::kGpu: return QStringLiteral("gpu");
    case settings::GroupKind::kStorage: return QStringLiteral("storage");
    case settings::GroupKind::kLogs: return QStringLiteral("logs");
    case settings::GroupKind::kUpdates: return QStringLiteral("updates");
    case settings::GroupKind::kAppIcon: return QStringLiteral("app_icon");
    case settings::GroupKind::kLinks: return QStringLiteral("links");
    case settings::GroupKind::kLaunch: return QStringLiteral("launch");
    case settings::GroupKind::kThemes: return QStringLiteral("themes");
    case settings::GroupKind::kBackground: return QStringLiteral("background");
    case settings::GroupKind::kSurface: return QStringLiteral("surface");
    }
    return QStringLiteral("settings");
}

bool Typed(SettingItem::Kind kind) {
    return kind == SettingItem::Text || kind == SettingItem::Secret || kind == SettingItem::File ||
           kind == SettingItem::HostPort;
}

RecordList* BuildRows(const ConfigController& config, const settings::Group& group, bool appimage, QObject* parent) {
    auto* rows = new RecordList(
        {"label", "note", "placeholder", "unit", "zeroLabel", "joiner", "fill", "items", "keys", "section"}, parent);
    std::string_view section;
    for (const settings::Row& row : group.rows) {
        if (row.appimage_only && !appimage) continue;
        QList<QObject*> items;
        QStringList keys;
        for (std::string_view key : row.keys) {
            if (SettingItem* item = config.Find(key)) {
                items.append(item);
                keys.append(item->key());
            }
        }
        if (items.isEmpty()) continue;
        const auto* first = static_cast<const SettingItem*>(items.front());
        const QString hint = ToQString(row.hint);
        const bool typed = Typed(first->kind());
        rows->Append(
            {row.label.empty() ? first->label() : ToQString(row.label), typed ? QString() : hint,
             typed ? hint : QString(), ToQString(row.unit), ToQString(row.zero_label), ToQString(row.joiner),
             typed && !row.short_text, QVariant::fromValue(items), keys,
             row.section != section ? ToQString(row.section) : QString()});
        section = row.section;
    }
    return rows;
}

RecordList* BuildCards(const ConfigController& config, const settings::Page& page, bool app_icon, bool appimage,
                       QObject* parent) {
    auto* cards = new RecordList({"cardId", "kind", "title", "description", "switchItem", "rows", "heading"}, parent);
    std::string_view section;
    for (const settings::Group& group : page.groups) {
        if (group.kind == settings::GroupKind::kAppIcon && !app_icon) continue;
        cards->Append(
            {ToQString(group.id), KindName(group.kind), ToQString(group.title), ToQString(group.description),
             QVariant::fromValue(config.Find(group.switch_key)),
             QVariant::fromValue(BuildRows(config, group, appimage, cards)),
             group.section != section ? ToQString(group.section) : QString()});
        section = group.section;
    }
    return cards;
}

}

RecordList* BuildPages(const ConfigController& config, QObject* parent, bool app_icon, bool appimage) {
    // heading: the section, on its first page only; section: on every page.
    auto* pages =
        new RecordList({"pageId", "title", "subtitle", "glyph", "kind", "cards", "heading", "section"}, parent);
    std::string_view section;
    for (const settings::Page& page : settings::Layout()) {
        pages->Append(
            {ToQString(page.id), ToQString(page.title), ToQString(page.subtitle), ToQString(page.icon),
             page.kind == settings::PageKind::kFlags ? QStringLiteral("flags") : QStringLiteral("settings"),
             QVariant::fromValue(BuildCards(config, page, app_icon, appimage, pages)),
             page.section != section ? ToQString(page.section) : QString(), ToQString(page.section)});
        section = page.section;
    }
    return pages;
}

}
