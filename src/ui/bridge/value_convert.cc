// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/value_convert.h"

#include <QCoreApplication>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>

#include "nightcap/config/bindable_keys.h"

namespace nightcap::ui {
namespace {

using settings::Control;
using settings::FrameRate;
using settings::Setting;
using settings::Value;

template <typename... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

QString Translate(const char* text) { return QCoreApplication::translate("nightcap::ui::Values", text); }

QVariantMap FrameRateMap(const FrameRate& rate) {
    return {
        {QStringLiteral("choice"), FrameRateChoice(rate)},
        {QStringLiteral("fps"), rate.mode == FrameRate::Mode::kFixed ? rate.fixed_fps : 0}};
}

}

QString ToQString(std::string_view text) { return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())); }

QString ToQString(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

std::string ToStdString(const QString& text) { return text.toStdString(); }

std::filesystem::path ToPath(const QString& text) { return std::filesystem::path(text.toStdString()); }

QString FrameRateChoice(const FrameRate& rate) {
    switch (rate.mode) {
    case FrameRate::Mode::kDisplay: return QStringLiteral("display");
    case FrameRate::Mode::kUnlimited: return QStringLiteral("unlimited");
    case FrameRate::Mode::kVrr: return QStringLiteral("vrr");
    case FrameRate::Mode::kFixed: return ToQString(kCustomFrameRate);
    case FrameRate::Mode::kUnmanaged: break;
    }
    return QString();
}

FrameRate MakeFrameRate(const QString& choice, qint64 custom) {
    if (choice == QLatin1String("display")) return {FrameRate::Mode::kDisplay, 0};
    if (choice == QLatin1String("unlimited")) return {FrameRate::Mode::kUnlimited, 0};
    if (choice == QLatin1String("vrr")) return {FrameRate::Mode::kVrr, 0};
    if (choice == ToQString(kCustomFrameRate)) return {FrameRate::Mode::kFixed, static_cast<int>(custom)};
    return {};
}

QVariant ToVariant(const Setting& setting, const Value& value) {
    (void)setting;
    return std::visit(Overloaded{
                          [](std::monostate) { return QVariant(); }, [](bool flag) { return QVariant(flag); },
                          [](std::int64_t number) { return QVariant(static_cast<qlonglong>(number)); },
                          [](double real) { return QVariant(real); },
                          [](const std::string& text) { return QVariant(ToQString(text)); },
                          [](const FrameRate& rate) { return QVariant(FrameRateMap(rate)); },
                          [](const std::filesystem::path& path) { return QVariant(ToQString(path)); }},
                      value);
}

Value FromVariant(const Setting& setting, const QVariant& value) {
    if (!value.isValid() || value.isNull()) return std::monostate{};
    switch (setting.control) {
    case Control::kToggle: return value.toBool();
    case Control::kNumber:
    case Control::kSlider: return settings::NumberValue(setting, value.toDouble());
    case Control::kFrameRate: {
        const QVariantMap map = value.toMap();
        return MakeFrameRate(map.value(QStringLiteral("choice")).toString(),
                             map.value(QStringLiteral("fps")).toLongLong());
    }
    case Control::kFile:
    case Control::kPicture: {
        const QString path = value.userType() == QMetaType::QUrl ? value.toUrl().toLocalFile() : value.toString();
        if (path.isEmpty()) return std::monostate{};
        return ToPath(path);
    }
    case Control::kChoice:
    case Control::kKey:
    case Control::kDevice: return ToStdString(value.toString());
    case Control::kChoiceOrFile: {
        const QString text =
            value.userType() == QMetaType::QUrl ? value.toUrl().toLocalFile() : value.toString().trimmed();
        if (text.isEmpty()) return std::monostate{};
        return ToStdString(text);
    }
    case Control::kText:
    case Control::kSecret:
    case Control::kHostPort: {
        const QString text = value.toString().trimmed();
        if (text.isEmpty()) return std::monostate{};
        return ToStdString(text);
    }
    case Control::kAction: break;
    }
    return std::monostate{};
}

QString DisplayText(const Setting& setting, const Value& value) {
    const Value shown = settings::EffectiveValue(setting, value);
    if (setting.control == Control::kSecret) return QString();
    if (const auto* flag = std::get_if<bool>(&shown)) return *flag ? Translate("On") : Translate("Off");
    if (const auto* number = std::get_if<std::int64_t>(&shown)) return QString::number(*number);
    if (const auto* rate = std::get_if<FrameRate>(&shown)) {
        if (rate->mode == FrameRate::Mode::kFixed) return Translate("%1 fps").arg(rate->fixed_fps);
        const std::string choice = FrameRateChoice(*rate).toStdString();
        const auto found = std::ranges::find(setting.choices, choice, &settings::Choice::value);
        return found == setting.choices.end() ? ToQString(choice) : ToQString(found->label);
    }
    if (const auto* path = std::get_if<std::filesystem::path>(&shown)) return ToQString(*path);
    if (const auto* text = std::get_if<std::string>(&shown)) {
        if (setting.control == Control::kKey) {
            const config::BindableKey* key = config::FindKeyByName(*text);
            return key != nullptr ? ToQString(key->label) : Translate("Off");
        }
        if (const auto choice = settings::CanonicalChoice(setting, *text)) {
            const auto found = std::ranges::find(setting.choices, *choice, &settings::Choice::value);
            if (found != setting.choices.end()) return ToQString(found->label);
        }
        return ToQString(*text);
    }
    return QString();
}

}
