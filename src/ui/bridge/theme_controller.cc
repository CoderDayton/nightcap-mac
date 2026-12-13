// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/theme_controller.h"

#include <QGuiApplication>
#include <QRegularExpression>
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

struct Swatch {
    const char* name;
    QColor color;
};

// Mid-light colors that hold up on dark and light windows alike; amber and green take dark text.
const std::array kSwatches = {
    Swatch{"Blue", QColor(0x3b, 0x7d, 0xd8)},  Swatch{"Teal", QColor(0x1f, 0x9e, 0x8f)},
    Swatch{"Green", QColor(0x4c, 0xa8, 0x5a)}, Swatch{"Amber", QColor(0xe0, 0xa0, 0x30)},
    Swatch{"Coral", QColor(0xe0, 0x64, 0x4f)}, Swatch{"Rose", QColor(0xd4, 0x50, 0x7f)},
};

bool IsAccent(const QString& color) {
    static const QRegularExpression kHex(QStringLiteral("^#[0-9a-f]{6}$"));
    return color.isEmpty() || kHex.match(color).hasMatch();
}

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

ThemeController::ThemeController(ConfigController* config, QString theme, QString accent, QObject* parent)
    : QObject(parent), config_(config), override_(std::move(theme)), accent_override_(accent.toLower()) {
    if (!IsAccent(accent_override_)) accent_override_.clear();
    Resolve();
    for (const QString& key : {QStringLiteral("launcher.theme"), QStringLiteral("launcher.accent")}) {
        if (SettingItem* item = config_->item(key); item != nullptr) {
            connect(item, &SettingItem::valueChanged, this, &ThemeController::Resolve);
        }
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

QColor ThemeController::themeAccent() const {
    return FindBuiltIn(current_)->own_colors ? kNightcapAccent : DesktopPalette().color(QPalette::Highlight);
}

QVariantList ThemeController::accents() const {
    QVariantList list;
    for (const Swatch& swatch : kSwatches) {
        list.append(
            QVariantMap{{QStringLiteral("name"), tr(swatch.name)}, {QStringLiteral("color"), swatch.color.name()}});
    }
    return list;
}

bool ThemeController::chooseAccent(const QString& color) {
    const QString chosen = color.toLower();
    SettingItem* item = config_->item(QStringLiteral("launcher.accent"));
    if (!IsAccent(chosen) || item == nullptr) return false;
    const bool saved = item->set(chosen);
    if (saved) accent_override_.clear();
    Resolve();
    return saved;
}

void ThemeController::FollowWithColors() {
    colors_ = true;
    UseOwnColors(FindBuiltIn(current_)->own_colors);
    UseAccent(accent_.isEmpty() ? QColor() : QColor(accent_));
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

    QString accent = accent_override_;
    if (const settings::ConfigEditor* editor = config_->editor(); editor != nullptr && accent.isEmpty()) {
        const settings::Value stored = editor->Stored("launcher.accent");
        if (const auto* text = std::get_if<std::string>(&stored); text != nullptr) {
            accent = QString::fromStdString(*text).toLower();
        }
    }
    if (!IsAccent(accent)) accent.clear();

    if (current_ == QLatin1String(theme->id) && accent_ == accent) return;
    current_ = QLatin1String(theme->id);
    accent_ = accent;
    if (colors_) {
        UseOwnColors(theme->own_colors);
        UseAccent(accent_.isEmpty() ? QColor() : QColor(accent_));
    }
    emit changed();
}

}
