// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/studio_menu_controller.h"

#include <system_error>
#include <utility>

#include "bridge/value_convert.h"

namespace nightcap::ui {

StudioMenuController::StudioMenuController(desktop::StudioEntryPlaces places,
                                           std::function<void(const std::filesystem::path&)> written, QObject* parent)
    : QObject(parent), places_(std::move(places)), written_(std::move(written)) {}

void StudioMenuController::refresh() {
    std::error_code ignored;
    available_ = !places_.program.empty() || std::filesystem::exists(places_.entry, ignored);
    shown_ = desktop::studio_entry_shown(places_);
    emit changed();
}

void StudioMenuController::set(bool on) {
    const Result<void> done = desktop::show_studio_entry(places_, on);
    error_ = done ? QString() : ToQString(done.error().message);
    if (done && written_) written_(places_.entry.parent_path());
    refresh();
}

void StudioMenuController::dismiss() {
    error_.clear();
    emit changed();
}

}
