// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

class QDBusConnection;
class QUrl;

namespace nightcap::ui {

// False when the running desktop portal has no display, so the programs it starts end at once. True when unknown.
bool PortalHasDisplay(const QDBusConnection& bus);

// Opens a folder or link in its default program: through the portal, as Qt does, unless the portal has no display.
bool OpenInDefaultProgram(const QUrl& url, const QDBusConnection& bus);

}
