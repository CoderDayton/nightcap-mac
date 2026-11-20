// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>

#include "bridge/config_controller.h"
#include "bridge/record_list.h"

namespace nightcap::ui {

RecordList* BuildPages(const ConfigController& config, QObject* parent);

}
