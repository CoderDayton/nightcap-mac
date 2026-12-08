// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QImage>
#include <QSignalSpy>
#include <QUrl>

#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

using test_support::WriteFile;

TEST_F(BridgeTest, PresencePreviewShowsTheIconOfTheDiscordAppInUse) {
    WriteFile(config_file(), "version: 1\n");
    Backend& backend = Start();
    PresencePreview* preview = backend.presence();
    const QUrl nightcap = preview->logo();
    EXPECT_EQ(nightcap, QUrl(QStringLiteral("qrc:/qt/qml/Nightcap/logo.svg")));

    QSignalSpy changed(preview, &PresencePreview::changed);
    ASSERT_TRUE(backend.config()->item(QStringLiteral("integrations.discord_rpc.app"))->set(QStringLiteral("roblox")));
    EXPECT_GE(changed.count(), 1);
    const QUrl roblox = preview->logo();
    ASSERT_EQ(roblox.scheme(), QStringLiteral("qrc"));
    const QImage icon(QStringLiteral(":") + roblox.path());
    EXPECT_EQ(icon.size(), QSize(250, 250));

    ASSERT_TRUE(backend.config()
                    ->item(QStringLiteral("integrations.discord_rpc.application_id"))
                    ->set(QStringLiteral("123456789012345678")));
    EXPECT_EQ(preview->logo(), nightcap);
}

}
}
