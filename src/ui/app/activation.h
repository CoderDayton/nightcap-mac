// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

class QWindow;

namespace nightcap::ui {

void PassActivationToken(QWindow& window, const QString& token);

}
