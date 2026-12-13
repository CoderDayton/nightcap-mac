// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/theme_controller.h"

#include <QGuiApplication>
#include <QStyleHints>
#include <QVariantMap>

#include <array>
#include <cstdint>

#include "app/identity.h"
#include "bridge/config_controller.h"
#include "bridge/setting_item.h"

namespace nightcap::ui {
namespace {

struct BuiltIn {
    const char* id;
    const char* name;
    // Nightcap's own palette, or the desktop's.
    bool own_colors;
    std::int64_t corner_radius;
};

constexpr std::array kBuiltIns = {
    BuiltIn{"nightcap", "Nightcap", true, 7},
    BuiltIn{"desktop", "Desktop", false, 7},
};

const BuiltIn* FindBuiltIn(const QString& id) {
    for (const BuiltIn& theme : kBuiltIns) {
        if (id == QLatin1String(theme.id)) return &theme;
    }
    return nullptr;
}

QVariantMap Tile(const BuiltIn& theme) {
    const QPalette palette = theme.own_colors ? NightcapPalette() : DesktopPalette();
    return {
        {QStringLiteral("id"), QLatin1String(theme.id)},
        {QStringLiteral("name"), QLatin1String(theme.name)},
        {QStringLiteral("by"), ThemeController::tr("Built in")},
        {QStringLiteral("window"), palette.color(QPalette::Window)},
        {QStringLiteral("card"), palette.color(QPalette::AlternateBase)},
        {QStringLiteral("accent"), palette.color(QPalette::Highlight)},
        {QStringLiteral("text"), palette.color(QPalette::WindowText)}};
}

}

ThemeController::ThemeController(ConfigController* config, QString override, QObject* parent)
    : QObject(parent), config_(config), override_(std::move(override)) {
    Resolve();
    if (SettingItem* item = config_->item(QStringLiteral("launcher.theme")); item != nullptr) {
        connect(item, &SettingItem::valueChanged, this, &ThemeController::Resolve);
    }
    // The Desktop tile is drawn in the desktop's colors; identity's ApplyColors announces new ones on the style
    // hints, after a new color scheme or accent.
    QGuiApplication::styleHints()->installEventFilter(this);
}

bool ThemeController::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::ApplicationPaletteChange) emit changed();
    return QObject::eventFilter(watched, event);
}

QVariantList ThemeController::themes() const {
    QVariantList list;
    for (const BuiltIn& theme : kBuiltIns) list.append(Tile(theme));
    return list;
}

bool ThemeController::choose(const QString& id) {
    SettingItem* item = config_->item(QStringLiteral("launcher.theme"));
    if (FindBuiltIn(id) == nullptr || item == nullptr) return false;
    const bool saved = item->set(id);
    // Saving what the file already holds changes no value, so nothing else resolves the dropped override.
    if (saved) override_.clear();
    Resolve();
    return saved;
}

void ThemeController::FollowWithColors() {
    colors_ = true;
    UseOwnColors(FindBuiltIn(current_)->own_colors);
}

void ThemeController::Resolve() {
    QString id = FindBuiltIn(override_) != nullptr ? override_ : QString();
    if (const settings::ConfigEditor* editor = config_->editor(); editor != nullptr && id.isEmpty()) {
        // Reads launcher.desktop_colors: true as desktop while launcher.theme is unset.
        const settings::Value named = editor->Stored("launcher.theme");
        if (const auto* text = std::get_if<std::string>(&named); text != nullptr) id = QString::fromStdString(*text);
    }
    const BuiltIn* theme = FindBuiltIn(id);
    if (theme == nullptr) theme = &kBuiltIns.front();
    config_->SetThemeDefaults({{"launcher.corner_radius", theme->corner_radius}});
    if (current_ == QLatin1String(theme->id)) return;
    current_ = QLatin1String(theme->id);
    if (colors_) UseOwnColors(theme->own_colors);
    emit changed();
}

}
