// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/theme_controller.h"

#include <QGuiApplication>
#include <QRegularExpression>
#include <QStyleHints>
#include <QUrl>
#include <QVariantMap>

#include <array>
#include <utility>

#include "app/identity.h"
#include "bridge/config_controller.h"
#include "bridge/setting_item.h"
#include "bridge/value_convert.h"
#include "nightcap/settings/config_editor.h"

namespace nightcap::ui {
namespace {

constexpr std::string_view kColors = "launcher.desktop_colors";
constexpr std::string_view kAccent = "launcher.accent";
constexpr std::string_view kPicture = "launcher.background_file";

struct BuiltIn {
    const char* id;
    const char* name;
};

// Each is the defaults. Themes leave the desktop-colors switch alone, so it works with any of them.
constexpr std::array kBuiltIns = {BuiltIn{"nightcap", "Nightcap"}};

struct Swatch {
    const char* name;
    QColor color;
};

// Muted mid-light colors near the Nightcap purple's saturation, holding up on dark and light windows alike.
const std::array kSwatches = {
    Swatch{"Blue", QColor(0x56, 0x7d, 0xb3)},  Swatch{"Teal", QColor(0x4b, 0x9b, 0x90)},
    Swatch{"Green", QColor(0x56, 0x9f, 0x62)}, Swatch{"Amber", QColor(0xcb, 0x9d, 0x4d)},
    Swatch{"Coral", QColor(0xc6, 0x64, 0x53)}, Swatch{"Rose", QColor(0xb6, 0x54, 0x76)},
};

bool IsAccent(const QString& color) {
    static const QRegularExpression kHex(QStringLiteral("^#[0-9a-f]{6}$"));
    return color.isEmpty() || kHex.match(color).hasMatch();
}

std::string FullKey(std::string_view key) { return "launcher." + std::string(key); }

const settings::Setting& SettingFor(std::string_view key) { return *settings::FindSetting(key); }

template <typename T>
const T* Held(const std::map<std::string, settings::Value, std::less<>>& values, std::string_view key) {
    const auto found = values.find(key);
    return found == values.end() ? nullptr : std::get_if<T>(&found->second);
}

bool ShowsPicture(const std::map<std::string, settings::Value, std::less<>>& values) {
    const auto* background = Held<std::string>(values, "launcher.background");
    return background != nullptr && *background == "picture";
}

QVariantMap Tile(const QString& id, const QString& name, const QString& by, bool desktop_colors,
                 const QString& accent) {
    const QPalette palette = desktop_colors ? DesktopPalette() : NightcapPalette();
    return {
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), name},
        {QStringLiteral("by"), by},
        {QStringLiteral("window"), palette.color(QPalette::Window)},
        {QStringLiteral("card"), palette.color(QPalette::AlternateBase)},
        {QStringLiteral("accent"),
         IsAccent(accent) && !accent.isEmpty() ? QColor(accent) : palette.color(QPalette::Highlight)},
        {QStringLiteral("text"), palette.color(QPalette::WindowText)},
        {QStringLiteral("user"), false},
        {QStringLiteral("thumb"), QUrl()}};
}

}

ThemeController::ThemeController(ConfigController* config, QString accent, std::filesystem::path themes_root,
                                 QObject* parent)
    : QObject(parent), config_(config), library_(std::move(themes_root)), accent_override_(accent.toLower()) {
    if (!IsAccent(accent_override_)) accent_override_.clear();
    Reload();
    Refresh();
    std::vector<std::string> watched = {std::string(kColors)};
    for (std::string_view key : kThemeKeys) watched.push_back(FullKey(key));
    for (const std::string& key : watched) {
        if (SettingItem* item = config_->Find(key); item != nullptr) {
            connect(item, &SettingItem::valueChanged, this, &ThemeController::Refresh);
        }
    }
    // The tiles are drawn in the desktop's colors while they're on; identity's ApplyColors announces new ones on
    // the style hints, after a new color scheme or accent.
    QGuiApplication::styleHints()->installEventFilter(this);
}

bool ThemeController::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::ApplicationPaletteChange) emit changed();
    return QObject::eventFilter(watched, event);
}

std::vector<ThemeController::Preset> ThemeController::Presets() const {
    std::vector<Preset> presets;
    for (const BuiltIn& theme : kBuiltIns) {
        presets.push_back({QLatin1String(theme.id), {}});
    }
    for (const UserTheme& theme : user_) {
        Preset preset{theme.id, {}};
        for (const auto& [key, text] : theme.file.values) {
            const std::string full = FullKey(key);
            preset.values.emplace(full, settings::ParseValue(SettingFor(full), text));
        }
        presets.push_back(std::move(preset));
    }
    return presets;
}

QVariantList ThemeController::themes() const {
    QVariantList list;
    for (const BuiltIn& theme : kBuiltIns) {
        list.append(Tile(QLatin1String(theme.id), QLatin1String(theme.name), tr("Built in"), !own_colors_,
                         studio_ ? themeAccent().name() : QString()));
    }
    for (const UserTheme& theme : user_) {
        const auto accent = theme.file.values.find("accent");
        QVariantMap tile = Tile(theme.id, theme.file.name, tr("Yours"), !own_colors_,
                                accent != theme.file.values.end() ? QString::fromStdString(accent->second) : QString());
        tile.insert(QStringLiteral("user"), true);
        std::error_code error;
        if (std::filesystem::is_regular_file(theme.preview(), error)) {
            // Stamped with the file's time, so an updated picture is loaded again and not taken from the cache.
            QUrl thumb = QUrl::fromLocalFile(ToQString(theme.preview()));
            const auto written = std::filesystem::last_write_time(theme.preview(), error);
            thumb.setQuery(QString::number(written.time_since_epoch().count()));
            tile.insert(QStringLiteral("thumb"), thumb);
        }
        list.append(tile);
    }
    return list;
}

bool ThemeController::Matches(const Values& values) const {
    const settings::ConfigEditor* editor = config_->editor();
    if (editor == nullptr) return false;
    for (std::string_view key : kThemeKeys) {
        const std::string full = FullKey(key);
        // A theme without a picture leaves the kept one alone, so it can't tell the theme apart.
        if (full == kPicture && !ShowsPicture(values)) continue;
        const auto given = values.find(full);
        const settings::Value value = given != values.end() ? given->second : settings::Value();
        if (!settings::SameValue(SettingFor(full), editor->Stored(full), value)) return false;
    }
    return true;
}

bool ThemeController::choose(const QString& id) {
    const std::vector<Preset> presets = Presets();
    const auto preset = std::ranges::find(presets, id, &Preset::id);
    if (preset == presets.end()) return false;
    std::vector<std::string> keys;
    for (std::string_view key : kThemeKeys) keys.push_back(FullKey(key));
    std::vector<std::pair<std::string_view, settings::Value>> values;
    for (const std::string& key : keys) {
        if (key == kPicture && !ShowsPicture(preset->values)) continue;
        const auto given = preset->values.find(key);
        values.emplace_back(key, given != preset->values.end() ? given->second : settings::Value());
    }
    const auto index = static_cast<std::size_t>(preset - presets.begin());
    const QString name =
        index < kBuiltIns.size() ? QLatin1String(kBuiltIns[index].name) : user_[index - kBuiltIns.size()].file.name;
    if (!config_->SetMany(values, tr("Switched to %1").arg(name))) return false;
    accent_override_.clear();
    Refresh();
    return true;
}

QColor ThemeController::themeAccent() const {
    // A desktop at a stock blue gets Nightcap's violet from DesktopPalette, so Studio's blue stands in for it there too.
    const QColor accent = own_colors_ ? kNightcapAccent : DesktopPalette().color(QPalette::Highlight);
    return studio_ && accent == kNightcapAccent ? kStudioAccent : accent;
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
    SettingItem* item = config_->Find(kAccent);
    if (!IsAccent(chosen) || item == nullptr) return false;
    const bool saved = item->set(chosen);
    if (saved) accent_override_.clear();
    Refresh();
    return saved;
}

std::optional<ThemeFile> ThemeController::CurrentLook() {
    const settings::ConfigEditor* editor = config_->editor();
    if (editor == nullptr) return std::nullopt;
    ThemeFile file;
    Values shown;
    for (std::string_view key : kThemeKeys) shown.emplace(FullKey(key), editor->Get(FullKey(key)));
    for (std::string_view key : kThemeKeys) {
        const std::string full = FullKey(key);
        // Only what differs from the defaults, so the file reads as what makes it.
        if (!editor->IsChanged(full)) continue;
        if (full == kPicture && !ShowsPicture(shown)) continue;
        if (std::optional<std::string> text = settings::FormatValue(SettingFor(full), shown.at(full))) {
            file.values.emplace(std::string(key), std::move(*text));
        }
    }
    if (ShowsPicture(shown) && !file.values.contains("background_file")) {
        SetProblem(tr("The picture can't be found. Choose it again, or pick another background."));
        return std::nullopt;
    }
    return file;
}

QString ThemeController::saveAs(const QString& name, const QImage& preview) {
    std::optional<ThemeFile> file = CurrentLook();
    if (!file) return QString();
    file->name = name;
    Result<QString> added = library_.Add(std::move(*file), preview);
    if (!SetProblem(added ? QString() : ToQString(added.error().message))) return QString();
    Reload();
    Refresh();
    emit changed();
    return *added;
}

bool ThemeController::rename(const QString& id, const QString& name) {
    const Result<void> renamed = library_.Rename(id, name);
    if (!SetProblem(renamed ? QString() : ToQString(renamed.error().message))) return false;
    Reload();
    emit changed();
    return true;
}

bool ThemeController::update(const QString& id, const QImage& preview) {
    std::optional<ThemeFile> file = CurrentLook();
    if (!file) return false;
    const Result<void> replaced = library_.Replace(id, std::move(*file), preview);
    if (!SetProblem(replaced ? QString() : ToQString(replaced.error().message))) return false;
    Reload();
    Refresh();
    emit changed();
    return true;
}

bool ThemeController::remove(const QString& id) {
    const Result<void> removed = library_.Remove(id);
    if (!SetProblem(removed ? QString() : ToQString(removed.error().message))) return false;
    Reload();
    Refresh();
    emit changed();
    return true;
}

bool ThemeController::SetProblem(const QString& problem) {
    if (problem_ != problem) {
        problem_ = problem;
        emit problemChanged();
    }
    return problem.isEmpty();
}

void ThemeController::Reload() { user_ = library_.List(); }

void ThemeController::ApplyColors() const {
    UseOwnColors(own_colors_);
    UseAccent(accent_.isEmpty() ? themeAccent() : QColor(accent_));
}

void ThemeController::FollowWithColors() {
    colors_ = true;
    ApplyColors();
}

void ThemeController::SetStudio(bool studio) {
    if (studio_ == studio) return;
    studio_ = studio;
    if (colors_) ApplyColors();
    emit changed();
}

void ThemeController::Refresh() {
    const settings::ConfigEditor* editor = config_->editor();
    if (editor == nullptr) return;
    const settings::Value colors = editor->Stored(kColors);
    const bool own_colors = !(std::holds_alternative<bool>(colors) && std::get<bool>(colors));

    QString accent = accent_override_;
    if (accent.isEmpty()) {
        const settings::Value stored = editor->Stored(kAccent);
        if (const auto* text = std::get_if<std::string>(&stored); text != nullptr) {
            accent = QString::fromStdString(*text).toLower();
        }
    }
    if (!IsAccent(accent)) accent.clear();

    QString current;
    for (const Preset& preset : Presets()) {
        if (Matches(preset.values)) {
            current = preset.id;
            break;
        }
    }

    if (current_ == current && accent_ == accent && own_colors_ == own_colors) return;
    current_ = current;
    accent_ = accent;
    own_colors_ = own_colors;
    if (colors_) ApplyColors();
    emit changed();
}

}
