// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>

#include "bridge/config_controller.h"
#include "bridge/record_list.h"

namespace nightcap::ui {

// `app_icon` false leaves out the App icon card, for sandboxes that can't
// write the user's icon theme; `appimage` adds the rows only an AppImage has.
RecordList* BuildPages(const ConfigController& config, QObject* parent, bool app_icon = true,
                       bool appimage = false);

}
