// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/gpu_controller.h"

#include "bridge/audio_controller.h"
#include "bridge/value_convert.h"

namespace nightcap::ui {
namespace {

constexpr std::string_view kKey = "graphics.gpu";

QString Marked(const settings::DeviceOption& option) {
    const QString label = ToQString(option.label);
    switch (option.mark) {
    case settings::DeviceMark::kNotFound: return GpuController::tr("%1 (not found)").arg(label);
    case settings::DeviceMark::kNotUnique: return GpuController::tr("%1 (several GPUs have this name)").arg(label);
    case settings::DeviceMark::kSameModel: return GpuController::tr("%1 (another of this model)").arg(label);
    case settings::DeviceMark::kByName: return GpuController::tr("%1 (by name)").arg(label);
    case settings::DeviceMark::kDeviceNumber:
    case settings::DeviceMark::kNone: break;
    }
    return label;
}

}

GpuController::GpuController(ConfigController* config, Worker* worker, std::shared_ptr<settings::GpuSource> source,
                             QObject* parent)
    : QObject(parent), config_(config), worker_(worker), source_(std::move(source)) {}

void GpuController::refresh() {
    if (busy_) return;
    if (source_ == nullptr) {
        Fill(fail("this build has no Vulkan"));
        emit changed();
        return;
    }
    busy_ = true;
    emit changed();
    worker_->Run(
        this, [source = source_](std::stop_token) { return source->List(); },
        [this](Result<std::vector<settings::DeviceOption>> gpus) {
            busy_ = false;
            Fill(gpus);
            emit changed();
        });
}

void GpuController::Fill(const Result<std::vector<settings::DeviceOption>>& gpus) {
    const settings::Setting* setting = settings::FindSetting(kKey);
    SettingItem* item = config_->Find(kKey);
    if (setting == nullptr || item == nullptr || config_->editor() == nullptr) return;
    listed_ = true;
    const settings::DeviceChoices choices = settings::MakeGpuChoices(*setting, gpus, item->choice().toStdString());
    note_ = choices.status == settings::DeviceListStatus::kUnavailable
                ? tr("The GPUs could not be listed. The saved choice still applies.")
                : QString();
    item->SetDeviceChoices(DeviceChoiceList(choices, Marked));
}

}
