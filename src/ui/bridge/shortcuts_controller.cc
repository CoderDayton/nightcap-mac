// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/shortcuts_controller.h"

#include <QUrl>

#include <cstdio>
#include <system_error>
#include <utility>

#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

bool Has(const std::filesystem::path& folder, const QString& place) {
    std::error_code ignored;
    return !folder.empty() && std::filesystem::exists(desktop::game_shortcut_file(folder, place.toLongLong()), ignored);
}

}

ShortcutsController::ShortcutsController(desktop::GameShortcutPlaces places,
                                         std::function<void(const std::filesystem::path&)> written, QObject* parent)
    : QObject(parent), places_(std::move(places)), written_(std::move(written)) {}

void ShortcutsController::refresh() {
    if (const Result<void> done = desktop::refresh_game_shortcuts(places_); !done)
        std::fprintf(stderr, "[launcher] game shortcuts: %s\n", done.error().message.c_str());
}

bool ShortcutsController::inAppMenu(const QString& place) const { return Has(places_.applications, place); }

bool ShortcutsController::onDesktop(const QString& place) const { return Has(places_.desktop, place); }

void ShortcutsController::toggleAppMenu(const QString& place, const QString& name, const QString& thumbnail) {
    if (Toggle(places_.applications, place, name, thumbnail, tr("Added %1 to the app menu").arg(name),
               tr("Removed %1 from the app menu").arg(name)) &&
        written_) {
        written_(places_.applications);
    }
}

void ShortcutsController::toggleDesktop(const QString& place, const QString& name, const QString& thumbnail) {
    Toggle(places_.desktop, place, name, thumbnail, tr("Added %1 to the desktop").arg(name),
           tr("Removed %1 from the desktop").arg(name));
}

bool ShortcutsController::Toggle(const std::filesystem::path& folder, const QString& place, const QString& name,
                                 const QString& thumbnail, const QString& added, const QString& removed) {
    const bool had = Has(folder, place);
    const Result<void> done = had ? desktop::remove_game_shortcut(places_, folder, place.toLongLong())
                                  : desktop::add_game_shortcut(places_, folder,
                                                               {place.toLongLong(), name.toStdString(),
                                                                QUrl(thumbnail).toLocalFile().toStdString()});
    emit said(!done ? ToQString(done.error().message) : had ? removed : added);
    return static_cast<bool>(done);
}

}
