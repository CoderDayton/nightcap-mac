// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace nightcap::webview {

// Bubblewrap, WebKit's sandbox, won't start for a non-root user holding any capability, whether the
// session handed it down or the file at `bubblewrap` grants it.
// Call before the first thread starts. Root keeps its capabilities, which Bubblewrap needs there.
// False, with errno set, if the kernel refused.
bool shed_capabilities(const char* bubblewrap = "/usr/bin/bwrap");

}
