// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/presence_preview.h"

#include <utility>

#include "nightcap/config/settings.h"

namespace nightcap::ui {
namespace {

constexpr std::string_view kPrefix = "integrations.discord_rpc.";
constexpr std::string_view kWatched[] = {"show_place_name", "show_elapsed_time", "join.enabled", "join.button_label",
                                         "text.title",      "text.playing",      "text.state",   "app",
                                         "application_id"};

struct Sample {
    const char* placeholder;
    const char* value;
};

constexpr Sample kSamples[] = {
    {"{place_name}", "Natural Disaster Survival"}, {"{creator_name}", "Stickmasterluke"}, {"{place_icon}", "icon"}};

}

PresencePreview::PresencePreview(ConfigController* config, QObject* parent) : QObject(parent), config_(config) {
    for (std::string_view key : kWatched) {
        if (const SettingItem* item = config_->Find(std::string(kPrefix) + std::string(key))) {
            connect(item, &SettingItem::valueChanged, this, &PresencePreview::changed);
        }
    }
}

QString PresencePreview::Render(QString text, bool named) {
    for (const Sample& sample : kSamples) {
        const QLatin1String placeholder(sample.placeholder);
        if (!text.contains(placeholder)) continue;
        if (!named) return QString();
        text.replace(placeholder, QString::fromUtf8(sample.value));
    }
    return text.trimmed();
}

QString PresencePreview::Text(std::string_view key) const {
    const SettingItem* item = config_->Find(std::string(kPrefix) + std::string(key));
    return item == nullptr ? QString() : item->value().toString();
}

bool PresencePreview::On(std::string_view key) const {
    const SettingItem* item = config_->Find(std::string(kPrefix) + std::string(key));
    return item != nullptr && item->value().toBool();
}

QString PresencePreview::title() const { return Render(Text("text.title"), On("show_place_name")); }

QString PresencePreview::details() const {
    const bool named = On("show_place_name");
    return named ? Render(Text("text.playing"), true) : Render(Text("text.state"), false);
}

QString PresencePreview::state() const { return On("show_place_name") ? Render(Text("text.state"), true) : QString(); }

QString PresencePreview::elapsed() const { return On("show_elapsed_time") ? tr("12:04 elapsed") : QString(); }

QString PresencePreview::button() const { return On("join.enabled") ? Text("join.button_label") : QString(); }

QUrl PresencePreview::logo() const {
    static const QUrl kNightcap(QStringLiteral("qrc:/qt/qml/Nightcap/logo.svg"));
    // The icon Discord shows for Roblox's app, from cdn.discordapp.com/app-icons/363445589247131668.
    static const QUrl kRoblox(QStringLiteral("qrc:/qt/qml/Nightcap/icons/roblox-discord.png"));
    config::DiscordRpcSettings discord;
    discord.app = Text("app") == QStringLiteral("roblox") ? config::DiscordApp::kRoblox : config::DiscordApp::kNightcap;
    discord.application_id = Text("application_id").toStdString();
    return config::DiscordApplicationId(discord) == config::kRobloxDiscordApplicationId ? kRoblox : kNightcap;
}

QStringList PresencePreview::placeholders() const {
    QStringList list;
    for (const Sample& sample : kSamples) list.append(QString::fromLatin1(sample.placeholder));
    return list;
}

}
