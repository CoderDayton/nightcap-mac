// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/audio_controller.h"

#include <QVariantMap>

#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

QString Marked(const settings::DeviceOption& option) {
    const QString label = ToQString(option.label);
    switch (option.mark) {
    case settings::DeviceMark::kNotFound: return AudioController::tr("%1 (not connected)").arg(label);
    case settings::DeviceMark::kNotUnique: return AudioController::tr("%1 (name used by several devices)").arg(label);
    case settings::DeviceMark::kDeviceNumber: return AudioController::tr("%1 (by device number)").arg(label);
    case settings::DeviceMark::kSameModel:
    case settings::DeviceMark::kByName:
    case settings::DeviceMark::kNone: break;
    }
    return label;
}

}

QVariantList DeviceChoiceList(const settings::DeviceChoices& choices, MarkedLabel marked) {
    QVariantList list;
    for (const settings::DeviceOption& option : choices.options) {
        QVariantMap entry;
        entry.insert(QStringLiteral("value"), ToQString(option.value));
        entry.insert(QStringLiteral("label"), marked(option));
        list.append(entry);
    }
    return list;
}

AudioController::AudioController(ConfigController* config, Worker* worker,
                                 std::shared_ptr<settings::AudioDeviceSource> source, QObject* parent)
    : QObject(parent), config_(config), worker_(worker), source_(std::move(source)) {}

void AudioController::refresh() {
    if (busy_ || source_ == nullptr) return;
    busy_ = true;
    emit changed();
    worker_->Run(
        this,
        [source = source_](std::stop_token) {
            return Listing{source->Names(settings::DeviceKind::kOutput), source->Names(settings::DeviceKind::kInput)};
        },
        [this](Listing listing) {
            busy_ = false;
            Fill(listing);
            emit changed();
        });
}

void AudioController::Fill(const Listing& listing) {
    const settings::ConfigEditor* editor = config_->editor();
    if (editor == nullptr) return;
    listed_ = true;
    note_.clear();
    for (const settings::Setting& setting : settings::Catalogue()) {
        if (setting.control != settings::Control::kDevice) continue;
        SettingItem* item = config_->Find(setting.key);
        if (item == nullptr) continue;
        const settings::DeviceKind kind = settings::DeviceKindOf(setting);
        if (kind == settings::DeviceKind::kGpu) continue;
        const bool input = kind == settings::DeviceKind::kInput;
        const settings::DeviceChoices choices =
            settings::MakeDeviceChoices(setting, input ? listing.input : listing.output, item->choice().toStdString());
        if (choices.status == settings::DeviceListStatus::kUnavailable) {
            note_ = tr("The audio devices could not be listed. The saved names still apply.");
        }
        item->SetDeviceChoices(DeviceChoiceList(choices, Marked));
    }
}

}
