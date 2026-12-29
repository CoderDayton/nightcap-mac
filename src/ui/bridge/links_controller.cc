// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/links_controller.h"

#include <system_error>

#include "bridge/value_convert.h"
#include "nightcap/desktop/app_menu.h"
#include "nightcap/identity.h"

namespace nightcap::ui {

LinkPlaces PlaceFilePlaces(LinkPlaces places) {
    for (std::filesystem::path& entry : places.entries) {
        entry.replace_filename(entry.filename() == desktop::kAppMenuEntryName ? desktop::kStudioMenuEntryName
                                                                              : std::string(kStudioId) + ".desktop");
    }
    return places;
}

LinksController::LinksController(LinkPlaces places, QObject* parent, desktop::LinkKind kind)
    : QObject(parent), places_(std::move(places)), kind_(kind) {}

void LinksController::Recheck() {
    if (shown_) refresh();
}

void LinksController::refresh() {
    shown_ = true;
    entry_.clear();
    for (const std::filesystem::path& entry : places_.entries) {
        std::error_code error;
        if (std::filesystem::exists(entry, error)) {
            entry_ = entry.filename().string();
            break;
        }
    }
    const desktop::RobloxLinkDefaults now = desktop::roblox_link_defaults(places_.lookup, places_.application_dirs);
    const bool join = kind_ == desktop::LinkKind::kJoin;
    const bool studio = kind_ == desktop::LinkKind::kStudio;
    const std::string& first = join ? now.player : studio ? now.studio_edit : now.place_files;
    const std::string& second = join ? now.deeplink : studio ? now.studio_sign_in : now.place_files;
    handled_ = !entry_.empty() && first == entry_ && second == entry_;
    other_.clear();
    const auto someone_else = [&](const std::string& app) { return !app.empty() && app != entry_; };
    const std::string& theirs = someone_else(first) ? first : second;
    if (!handled_ && someone_else(theirs)) {
        const std::string name = desktop::desktop_entry_name(places_.application_dirs, theirs);
        other_ = ToQString(name.empty() ? std::filesystem::path(theirs).stem().string() : name);
    }
    emit changed();
}

void LinksController::set(bool on) {
    if (entry_.empty()) return;
    const Result<void> done = on ? desktop::set_roblox_link_default(places_.user_file, entry_, kind_)
                                 : desktop::clear_roblox_link_default(places_.user_file, entry_, kind_);
    error_ = done ? QString() : ToQString(done.error().message);
    refresh();
    if (done && handled_ != on) {
        // A list read before the user's own, such as a desktop's <desktop>-mimeapps.list, decides.
        error_ = on ? QStringLiteral("Another mimeapps.list picks the app for these first")
                    : QStringLiteral("Another mimeapps.list still names Nightcap for these");
        emit changed();
    }
}

QString LinksController::grant() const {
    return places_.install == "flatpak" ? QString::fromLatin1(desktop::kFlatpakLinksGrant) : QString();
}

void LinksController::dismiss() {
    if (error_.isEmpty()) return;
    error_.clear();
    emit changed();
}

}
