// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/theme_file.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

#include "nightcap/config/load.h"
#include "nightcap/runtime/env.h"
#include "nightcap/settings/schema.h"

namespace nightcap::ui {
namespace {

using settings::Control;

class NoVariables final : public runtime::Environment {
public:
    std::optional<std::string> Get(std::string_view) const override { return std::nullopt; }
};

const settings::Setting& SettingFor(std::string_view key) {
    return *settings::FindSetting("launcher." + std::string(key));
}

bool IsThemeKey(const QString& key) {
    return std::ranges::any_of(kThemeKeys, [&](std::string_view known) { return key == QLatin1String(known); });
}

std::string Fail(const QString& message) { return message.toStdString(); }

// The value as config.yaml spells it, and as YAML for checking. A string goes in as a JSON string, which YAML
// reads as the same double-quoted text.
Result<std::pair<std::string, std::string>> Spell(const QString& key, const QJsonValue& value) {
    if (value.isBool()) {
        const std::string text = value.toBool() ? "true" : "false";
        return std::pair{text, text};
    }
    if (value.isDouble()) {
        const double number = value.toDouble();
        if (std::trunc(number) == number && std::abs(number) <= 1e6) {
            const std::string text = std::to_string(static_cast<long long>(number));
            return std::pair{text, text};
        }
    }
    if (value.isString() && value.toString().size() <= 4096 &&
        std::ranges::none_of(value.toString(), [](QChar ch) { return ch.category() == QChar::Other_Control; })) {
        const QByteArray quoted = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
        return std::pair{value.toString().toStdString(), quoted.mid(1, quoted.size() - 2).toStdString()};
    }
    return fail(Fail(QStringLiteral("The theme's %1 must be a whole number, true, false or text").arg(key)));
}

Result<void> CheckAsConfig(const std::string& yaml_values) {
    const config::LoadResult loaded = config::LoadText(NoVariables(), "version: 1\nlauncher:\n" + yaml_values);
    if (!loaded) return fail(loaded.error);
    if (!loaded.ignored.empty()) return fail("The theme's " + loaded.ignored.front().reason);
    return {};
}

QJsonValue AsJson(std::string_view key, const std::string& text) {
    switch (SettingFor(key).control) {
    case Control::kToggle: return text == "true";
    case Control::kSlider:
    case Control::kNumber: return std::stod(text);
    default: return QString::fromStdString(text);
    }
}

}

QString CleanThemeName(const QString& name) {
    const QString clean = name.simplified();
    if (clean.isEmpty() || clean.size() > kMaximumThemeName) return QString();
    if (std::ranges::any_of(clean, [](QChar ch) { return !ch.isPrint(); })) return QString();
    return clean;
}

Result<ThemeFile> ParseThemeFile(const QByteArray& json) {
    if (json.size() > kMaximumThemeJson) return fail("theme.json is over 16 KB");
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) return fail("theme.json isn't valid JSON");
    const QJsonObject root = document.object();
    for (const QString& field : root.keys()) {
        if (field != QLatin1String("format") && field != QLatin1String("name") && field != QLatin1String("settings"))
            return fail(Fail(QStringLiteral("theme.json has an unknown field, %1").arg(field)));
    }

    const QJsonValue format = root.value(QStringLiteral("format"));
    if (!format.isDouble() || format.toDouble() < 1 || std::trunc(format.toDouble()) != format.toDouble()) {
        return fail("theme.json has no format number");
    }
    if (format.toDouble() > kThemeFormat) return fail("This theme was made by a newer Nightcap");

    ThemeFile theme;
    const QJsonValue name = root.value(QStringLiteral("name"));
    theme.name = name.isString() ? CleanThemeName(name.toString()) : QString();
    if (theme.name.isEmpty()) return fail("The theme needs a name of 1 to 48 characters");

    const QJsonValue values = root.value(QStringLiteral("settings"));
    if (!values.isUndefined() && !values.isObject()) return fail("The theme's settings must be a JSON object");
    std::string yaml;
    const QJsonObject object = values.toObject();
    for (auto entry = object.begin(); entry != object.end(); ++entry) {
        // Saved by themes from before the desktop's colors became a switch of their own.
        if (entry.key() == QLatin1String("desktop_colors")) continue;
        if (!IsThemeKey(entry.key())) {
            return fail(Fail(QStringLiteral("The theme sets %1, which themes can't change").arg(entry.key())));
        }
        NIGHTCAP_TRY(spelled, Spell(entry.key(), entry.value()));
        const std::string key = entry.key().toStdString();
        yaml += "  " + key + ": " + spelled.second + "\n";
        theme.values.emplace(key, std::move(spelled.first));
    }
    NIGHTCAP_TRY_VOID(CheckAsConfig(yaml));
    return theme;
}

QByteArray WriteThemeFile(const ThemeFile& theme) {
    QJsonObject values;
    for (const auto& [key, text] : theme.values) values.insert(QString::fromStdString(key), AsJson(key, text));
    const QJsonObject root{
        {QStringLiteral("format"), kThemeFormat},
        {QStringLiteral("name"), theme.name},
        {QStringLiteral("settings"), values},
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

}
