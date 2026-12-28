// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace nightcap::webview {

// Bubblewrap, WebKit's sandbox, refuses to start for a user other than root that holds any capability,
// and some desktop sessions hand one to every program. Call before the first thread: it covers only its
// own. Root keeps its capabilities, which Bubblewrap needs there. False if the kernel refused.
bool drop_inherited_capabilities();

}
