// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPalette>
#include <Qt>

#include <optional>
#include <string_view>

class QElapsedTimer;
class QGuiApplication;
class QObject;

namespace nightcap::ui {

void ChooseRenderer();
void ChooseControlsStyle();
void ChoosePlatformTheme();
void ApplyIdentity(QGuiApplication& application);
void ReportFirstFrame(QObject* root, const QElapsedTimer& started);

bool WantsPortalTheme(std::string_view desktop, bool theme_chosen);
QPalette BreezePalette(bool dark);
std::optional<QPalette> PaletteFor(Qt::ColorScheme scheme, const QPalette& current);

}
