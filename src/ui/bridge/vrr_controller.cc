// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/vrr_controller.h"

#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScreen>
#include <QStringList>

#include "bridge/setting_item.h"
#include "nightcap/perf/vrr.h"

namespace nightcap::ui {
namespace {

constexpr std::string_view kKey = "graphics.frame_rate_limit";
constexpr int kToolTimeoutMs = 3000;

// Empty when the tool is missing, fails or takes too long.
QByteArray Output(const QString& program, const QStringList& arguments) {
    QProcess process;
    process.start(program, arguments);
    if (!process.waitForFinished(kToolTimeoutMs)) return {};
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) return {};
    return process.readAllStandardOutput();
}

}

VrrSetting KdeVrrSetting(const QByteArray& json, const QString& screen) {
    for (const QJsonValue& value : QJsonDocument::fromJson(json).object().value(QLatin1String("outputs")).toArray()) {
        const QJsonObject output = value.toObject();
        if (output.value(QLatin1String("name")).toString() != screen) continue;
        const QJsonValue policy = output.value(QLatin1String("vrrPolicy"));
        if (!policy.isDouble()) return VrrSetting::kUnknown;
        // KScreen::Output::VrrPolicy: 0 is Never; Always and Automatic both allow it.
        return policy.toInt() == 0 ? VrrSetting::kOff : VrrSetting::kOn;
    }
    return VrrSetting::kUnknown;
}

VrrSetting GnomeVrrSetting(const QByteArray& json, const QString& screen) {
    // data: serial, monitors, logical monitors, properties. A monitor is [[connector, ...], modes, properties].
    const QJsonArray data = QJsonDocument::fromJson(json).object().value(QLatin1String("data")).toArray();
    for (const QJsonValue& value : data.at(1).toArray()) {
        const QJsonArray monitor = value.toArray();
        if (monitor.at(0).toArray().at(0).toString() != screen) continue;
        bool offers = false;
        bool current = false;
        for (const QJsonValue& entry : monitor.at(1).toArray()) {
            const QJsonObject properties = entry.toArray().last().toObject();
            const bool variable = properties.value(QLatin1String("refresh-rate-mode"))
                                      .toObject()
                                      .value(QLatin1String("data"))
                                      .toString() == QLatin1String("variable");
            offers |= variable;
            if (properties.value(QLatin1String("is-current")).toObject().value(QLatin1String("data")).toBool())
                current = variable;
        }
        if (current) return VrrSetting::kOn;
        // Without a variable mode listed, Mutter may simply not have the feature turned on.
        return offers ? VrrSetting::kOff : VrrSetting::kUnknown;
    }
    return VrrSetting::kUnknown;
}

VrrSetting SwayVrrSetting(const QByteArray& json, const QString& screen) {
    for (const QJsonValue& value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject output = value.toObject();
        if (output.value(QLatin1String("name")).toString() != screen) continue;
        const QString status = output.value(QLatin1String("adaptive_sync_status")).toString();
        if (status == QLatin1String("enabled")) return VrrSetting::kOn;
        return status == QLatin1String("disabled") ? VrrSetting::kOff : VrrSetting::kUnknown;
    }
    return VrrSetting::kUnknown;
}

VrrSource MakeVrrSource(QString desktops, bool sway) {
    return [desktops = std::move(desktops), sway](const QString& screen) -> VrrStatus {
        const std::vector<perf::VrrConnector> connectors = perf::ReadVrrConnectors();
        const bool none = perf::VrrScreen(connectors, {}) == perf::VrrScreenState::kIncapable;
        if (none || perf::VrrScreen(connectors, screen.toStdString()) == perf::VrrScreenState::kIncapable)
            return {VrrController::tr("This screen doesn't support VRR"), {}, none};
        VrrSetting setting = VrrSetting::kUnknown;
        QString how;
        if (sway) {
            setting =
                SwayVrrSetting(Output(QStringLiteral("swaymsg"),
                                      {QStringLiteral("-t"), QStringLiteral("get_outputs"), QStringLiteral("--raw")}),
                               screen);
            how = VrrController::tr("Turn on adaptive_sync in your Sway config");
        } else if (desktops.contains(QLatin1String("KDE"))) {
            setting = KdeVrrSetting(Output(QStringLiteral("kscreen-doctor"), {QStringLiteral("-j")}), screen);
            how = VrrController::tr("Turn on Adaptive Sync in Display settings");
        } else if (desktops.contains(QLatin1String("GNOME"))) {
            const QString name = QStringLiteral("org.gnome.Mutter.DisplayConfig");
            setting = GnomeVrrSetting(
                Output(QStringLiteral("busctl"),
                       {QStringLiteral("--user"), QStringLiteral("--json=short"), QStringLiteral("call"), name,
                        QStringLiteral("/org/gnome/Mutter/DisplayConfig"), name, QStringLiteral("GetCurrentState")}),
                screen);
            how = VrrController::tr("Turn on Variable Refresh Rate in Display settings");
        }
        switch (setting) {
        case VrrSetting::kOn: return {};
        case VrrSetting::kOff: return {how, {}};
        case VrrSetting::kUnknown: break;
        }
        return {
            {},
            VrrController::tr("VRR only works when adaptive sync is turned on in your desktop's display "
                              "settings. Nightcap can't check that here, so make sure it is on.")};
    };
}

VrrController::VrrController(ConfigController* config, Worker* worker, VrrSource source, QObject* parent)
    : QObject(parent), config_(config), worker_(worker), source_(std::move(source)) {
    if (source_ == nullptr) return;
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) refresh();
    });
    refresh();
}

void VrrController::refresh() {
    const QScreen* screen = QGuiApplication::primaryScreen();
    if (source_ == nullptr || screen == nullptr || busy_) return;
    busy_ = true;
    worker_->Run(
        this, [source = source_, name = screen->name()](std::stop_token) { return source(name); },
        [this](const VrrStatus& status) {
            busy_ = false;
            if (SettingItem* item = config_->Find(kKey))
                item->SetChoiceState(QStringLiteral("vrr"), status.blocked, status.notice);
            config_->SetVrrUnavailable(status.unavailable);
        },
        OnQuit::kCancel);
}

}
