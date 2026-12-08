// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/fleasion_controller.h"

#include "nightcap/runtime/env.h"

namespace nightcap::ui {
namespace {

constexpr std::string_view kEnabled = "integrations.fleasion.enabled";
constexpr std::string_view kPort = "integrations.fleasion.proxy_port";
constexpr std::string_view kMode = "integrations.fleasion.proxy_mode";
constexpr std::string_view kSystemProxy = "network.use_system_proxy";
constexpr std::string_view kProxy = "network.proxy";
constexpr std::string_view kScheme = "network.proxy_scheme";
constexpr std::string_view kUsername = "network.proxy_username";

}

FleasionController::FleasionController(ConfigController* config, Worker* worker, settings::FleasionProbe probe,
                                       QObject* parent)
    : QObject(parent), config_(config), worker_(worker), probe_(std::move(probe)) {
    connect(config_, &ConfigController::saved, this, &FleasionController::poll);
    connect(config_, &ConfigController::refreshed, this, &FleasionController::poll);
    if (const SettingItem* enabled = config_->Find(kEnabled)) {
        connect(enabled, &SettingItem::errorChanged, this, &FleasionController::changed);
        connect(enabled, &SettingItem::stateChanged, this, &FleasionController::changed);
    }
}

settings::FleasionSetup FleasionController::Setup() const {
    const settings::ConfigEditor* editor = config_->editor();
    if (editor == nullptr) return {};
    return settings::FleasionSetupFrom([editor](std::string_view key) { return editor->Stored(key); });
}

QString FleasionController::text() const {
    switch (report_.status) {
    case settings::FleasionStatus::kRunning: return tr("Running on %1").arg(report_.port);
    case settings::FleasionStatus::kNotRunning: return tr("Not running");
    case settings::FleasionStatus::kNeedsSober: return tr("Needs Sober");
    case settings::FleasionStatus::kNotChecked: return tr("Not checked");
    case settings::FleasionStatus::kOff: break;
    }
    return QString();
}

QString FleasionController::tone() const {
    switch (report_.status) {
    case settings::FleasionStatus::kRunning: return QStringLiteral("good");
    case settings::FleasionStatus::kNotRunning:
    case settings::FleasionStatus::kNeedsSober: return QStringLiteral("warn");
    default: return QStringLiteral("plain");
    }
}

bool FleasionController::blocked() const {
    const SettingItem* enabled = config_->Find(kEnabled);
    return enabled != nullptr && (!enabled->error().isEmpty() || !enabled->conflict().isEmpty());
}

void FleasionController::poll() {
    emit changed();
    if (probing_) return;
    probing_ = true;
    const settings::FleasionSetup setup = Setup();
    worker_->Run(
        this,
        [setup, probe = probe_](std::stop_token) {
            return settings::CheckFleasion(setup, runtime::ProcessEnvironment(), probe);
        },
        [this, asked = setup.port](settings::FleasionReport report) {
            probing_ = false;
            if (Setup().port != asked) return poll();
            report_ = report;
            emit changed();
        });
}

bool FleasionController::adopt() {
    SettingItem* system = config_->Find(kSystemProxy);
    SettingItem* proxy = config_->Find(kProxy);
    SettingItem* scheme = config_->Find(kScheme);
    SettingItem* username = config_->Find(kUsername);
    SettingItem* mode = config_->Find(kMode);
    SettingItem* port = config_->Find(kPort);
    SettingItem* enabled = config_->Find(kEnabled);
    if (!system || !proxy || !scheme || !username || !mode || !port || !enabled) return false;
    const QString address = QStringLiteral("127.0.0.1:%1").arg(port->number());
    const bool done = system->set(false) && username->set(QString()) && proxy->set(address) &&
                      scheme->choose(QStringLiteral("http")) && mode->choose(QStringLiteral("env")) &&
                      enabled->set(true);
    emit changed();
    return done;
}

}
