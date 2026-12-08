// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/notification.h"

#include <gtest/gtest.h>

#ifdef NIGHTCAP_TEST_DESKTOP_GIO
#include "desktop/notification_variant.h"
#endif

namespace nightcap::desktop {
namespace {

TEST(NotificationTest, PortalCallsGetUniqueIds) {
    const NotificationCall first = BuildNotificationCall(true, "Title", "Body", 1);
    const NotificationCall second = BuildNotificationCall(true, "Title", "Body", 2);
    EXPECT_EQ(first.bus_name, "org.freedesktop.portal.Desktop");
    EXPECT_EQ(first.object_path, "/org/freedesktop/portal/desktop");
    EXPECT_EQ(first.interface_name, "org.freedesktop.portal.Notification");
    EXPECT_EQ(first.method, "AddNotification");
    EXPECT_TRUE(first.portal);
    EXPECT_EQ(first.id.rfind("nightcap-", 0), 0u);
    EXPECT_NE(first.id, second.id);
}

TEST(NotificationTest, SessionCallsNameTheApp) {
    const NotificationCall call = BuildNotificationCall(false, "Title", "Body", 1);
    EXPECT_EQ(call.bus_name, "org.freedesktop.Notifications");
    EXPECT_EQ(call.object_path, "/org/freedesktop/Notifications");
    EXPECT_EQ(call.interface_name, "org.freedesktop.Notifications");
    EXPECT_EQ(call.method, "Notify");
    EXPECT_FALSE(call.portal);
    EXPECT_EQ(call.app_name, "Nightcap");
    EXPECT_EQ(call.app_icon, "io.github.CoderDayton.nightcap-mac");
    EXPECT_EQ(call.desktop_entry, "io.github.CoderDayton.nightcap-mac");
    EXPECT_EQ(call.title, "Title");
    EXPECT_EQ(call.body, "Body");
}

#ifdef NIGHTCAP_TEST_DESKTOP_GIO
TEST(NotificationTest, ParametersHaveTheSpecifiedShape) {
    const std::string portal = PrintNotificationParameters(BuildNotificationCall(true, "Title", "Body", 7));
    EXPECT_EQ(portal.rfind("(sa{sv}) ('nightcap-", 0), 0u) << portal;
    EXPECT_NE(portal.find("'title': <'Title'>"), std::string::npos) << portal;
    EXPECT_NE(portal.find("'body': <'Body'>"), std::string::npos) << portal;
    const std::string session = PrintNotificationParameters(BuildNotificationCall(false, "Title", "Body", 7));
    EXPECT_EQ(session.rfind("(susssasa{sv}i) ('Nightcap', ", 0), 0u) << session;
    for (const char* part : {"'Title'", "'Body'", "'desktop-entry': <'io.github.CoderDayton.nightcap-mac'>", "-1)"}) {
        EXPECT_NE(session.find(part), std::string::npos) << part << " in " << session;
    }
}
#endif

}
}
