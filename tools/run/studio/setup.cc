// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "studio/setup.h"

#include "cookie_storage.h"
#include "launch/dialogs.h"
#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coregraphics.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/darwin/libsystem.h"
#include "nightcap/darwin/security.h"
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
#include "nightcap/desktop/appearance.h"
#include "nightcap/instance/launch_link.h"
#endif
#ifdef NIGHTCAP_HAS_PLATFORM
#include "nightcap/platform/application.h"
#endif
#include "studio/client_files.h"
#include "studio/links.h"

namespace nightcap::run {

void use_studio_identity() {
    // The Player leaves its sign-in in the keychain for Studio; separate keychains keep the two signed in apart.
    darwin::set_keychain_name("studio");
    // Qt places Studio's windows by the real displays; the Player keeps the single display it has always seen.
    darwin::use_host_displays(true);
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    darwin::appkit::read_cursor_theme_with(desktop::ReadDesktopCursorTheme);
    darwin::appkit::read_double_click_time_with(desktop::ReadDesktopDoubleClickTime);
#endif
#ifdef NIGHTCAP_HAS_PLATFORM
    platform::UseStudioIdentity();
#endif
}

const config::StudioSettings* studio_settings(const Running& running) {
    return running.session ? &running.session->settings.studio : nullptr;
}

bool set_up_studio(const Start& start, const Running& running, const std::filesystem::path& bundle) {
    // Studio restarts, and opens test servers and clients, by starting itself as a child, which needs the sign-in too.
    const std::filesystem::path auth = start.paths.data_root() / "studio" / "auth";
    install_cookie_storage(start.environment, auth / "roblox.cookies.json", auth / "roblox.cookie", true);
    if (start.command.child) {
        darwin::set_exit_observer([](int) {
            flush_cookie_storage();
            darwin::flush_user_defaults();
        });
    }
    if (running.session) darwin::set_exit_observer(on_client_exit);
    if (!start.headless) {
        install_dialogs(start.environment);
        install_desktop_handlers(true);
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
        if (instance::is_studio_sign_in_link(start.link)) say_sign_in_ended();
#endif
    }
    use_studio_mcp_launcher(start.paths);
    return prepare_studio_flags(start.environment, start.paths, studio_settings(running), bundle, start.headless);
}

}
