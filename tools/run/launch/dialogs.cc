// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "launch/dialogs.h"

#include <cstddef>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

#include "nightcap/darwin/appkit.h"
#include "nightcap/darwin/coreservices.h"
#include "nightcap/darwin/foundation.h"
#include "nightcap/desktop/dialog.h"
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
#include "nightcap/desktop/browser.h"
#include "nightcap/desktop/files.h"
#include "nightcap/desktop/notification.h"
#include "studio/links.h"
#endif

namespace nightcap::run {
namespace {

std::optional<nightcap::desktop::DialogHelper> g_alert_dialogs;

#ifdef NIGHTCAP_HAS_DESKTOP_GIO
bool hand_file_to_desktop(nightcap::darwin::FileRequest request, const std::string& path) {
    switch (request) {
    case nightcap::darwin::FileRequest::kOpen: return nightcap::desktop::OpenLocalFile(path);
    case nightcap::darwin::FileRequest::kShowInFolder: return nightcap::desktop::ShowInFolder(path);
    case nightcap::darwin::FileRequest::kTrash: return nightcap::desktop::MoveToTrash(path);
    }
    return false;
}
#endif

std::optional<std::size_t> ask_alert(const nightcap::darwin::AlertRequest& alert) {
    if (!g_alert_dialogs) return std::nullopt;
    return g_alert_dialogs->Ask(alert.message, alert.informative, alert.buttons);
}
std::optional<std::string> ask_color(const std::string& color, const std::stop_token& stop) {
    return g_alert_dialogs->PickColor(color, stop);
}

std::vector<std::string> ask_files(const nightcap::darwin::appkit::FilePanel& panel) {
    using Panel = nightcap::darwin::appkit::FilePanel;
    using Question = nightcap::desktop::FileQuestion;
    Question question;
    question.kind = panel.kind == Panel::Kind::kSave     ? Question::Kind::kSave
                    : panel.kind == Panel::Kind::kFolder ? Question::Kind::kFolder
                    : panel.many                         ? Question::Kind::kOpenMany
                                                         : Question::Kind::kOpen;
    question.title = panel.title;
    question.accept = panel.accept;
    if (!panel.folder.empty()) question.location = panel.folder + (panel.folder.ends_with('/') ? "" : "/");
    question.location += panel.name;
    for (const nightcap::darwin::appkit::FileType& type : panel.types) {
        std::string patterns;
        for (const std::string& extension : type.extensions) patterns += (patterns.empty() ? "*." : " *.") + extension;
        // Qt reads the patterns from the last brackets, which the name may already have.
        const std::string name = type.name.substr(0, type.name.find(" ("));
        question.types.push_back(name + " (" + (patterns.empty() ? "*" : patterns) + ")");
    }
    return g_alert_dialogs->PickFiles(question);
}

}

void install_dialogs(const runtime::Environment& environment) {
    g_alert_dialogs = desktop::DialogHelper::Find(environment);
    if (!g_alert_dialogs) return;
    darwin::set_alert_handler(ask_alert);
    darwin::set_color_handler(ask_color);
    darwin::set_file_window_handler(ask_files);
}

void install_desktop_handlers(bool studio) {
#ifdef NIGHTCAP_HAS_DESKTOP_GIO
    darwin::set_notification_handler(desktop::ShowDesktopNotification);
    darwin::set_browser_handler(studio ? open_for_studio : desktop::OpenInDesktopBrowser);
    if (studio) darwin::set_file_handler(hand_file_to_desktop);
#else
    (void)studio;
#endif
}

}
