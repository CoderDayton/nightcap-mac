// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QVariant>

#include <filesystem>
#include <string>
#include <string_view>

#include "nightcap/settings/schema.h"

namespace nightcap::ui {

inline constexpr std::string_view kCustomFrameRate = "custom";

QString ToQString(std::string_view text);
QString ToQString(const std::filesystem::path& path);
inline QString ToQString(const std::string& text) { return ToQString(std::string_view(text)); }
inline QString ToQString(const char* text) { return ToQString(std::string_view(text)); }
std::string ToStdString(const QString& text);
std::filesystem::path ToPath(const QString& text);

QVariant ToVariant(const settings::Setting& setting, const settings::Value& value);
settings::Value FromVariant(const settings::Setting& setting, const QVariant& value);

QString FrameRateChoice(const settings::FrameRate& rate);
settings::FrameRate MakeFrameRate(const QString& choice, qint64 custom);

QString DisplayText(const settings::Setting& setting, const settings::Value& value);

}
