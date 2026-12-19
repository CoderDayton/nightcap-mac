// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QGuiApplication>
#include <QPainter>
#include <QRasterWindow>
#include <QTest>

#include <gtest/gtest.h>
#if NIGHTCAP_TEST_WAYLAND
#include <wayland-client.h>
#endif

#include "bridge/desktop_blur.h"

namespace nightcap::ui::testing {
namespace {

class Plain : public QRasterWindow {
protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter(this).fillRect(QRect(QPoint(), size()), QColor(30, 30, 40, 120));
    }
};

// Off Wayland nothing can blur but KWin through KWindowSystem, which a headless run never has.
TEST(DesktopBlur, WithoutACompositorNothingIsAsked) {
    if (QGuiApplication::platformName() == QLatin1String("wayland")) GTEST_SKIP() << "runs headless";
    EXPECT_EQ(DesktopBlur::Route(), DesktopBlur::Via::kNone);
    Plain window;
    window.resize(200, 100);
    DesktopBlur blur;
    blur.setTarget(&window);
    blur.setEnabled(true);
    window.show();
    EXPECT_FALSE(blur.applied());
}

#if NIGHTCAP_TEST_WAYLAND
// Needs a compositor with ext-background-effect-v1, such as a nested KWin 6.7+, and NIGHTCAP_WAYLAND_TEST=1.
TEST(DesktopBlurWayland, TheStandardRequestReachesTheCompositorAndSurvivesANewSurface) {
    if (QGuiApplication::platformName() != QLatin1String("wayland")) GTEST_SKIP() << "needs NIGHTCAP_WAYLAND_TEST=1";
    auto* app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    ASSERT_NE(app, nullptr);
    // The compositor's answer comes after connecting; whoever listens hears it.
    int told = 0;
    QObject listener;
    DesktopBlur::OnAvailabilityChange(&listener, [&told] { ++told; });
    Plain window;
    window.resize(240, 160);
    DesktopBlur blur;
    blur.setTarget(&window);
    blur.setRadius(8);
    blur.setEnabled(true);
    window.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&window));
    ASSERT_TRUE(QTest::qWaitFor([] { return DesktopBlur::Route() == DesktopBlur::Via::kStandard; }, 3000));
    EXPECT_GT(told, 0);
    EXPECT_TRUE(QTest::qWaitFor([&] { return blur.applied(); }, 3000));
    wl_display_roundtrip(app->display());
    // A malformed request would have ended the connection.
    EXPECT_EQ(wl_display_get_error(app->display()), 0);

    // A new native window has a new surface; asking on the old one's behalf would end the connection.
    window.destroy();
    window.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&window));
    EXPECT_TRUE(QTest::qWaitFor([&] { return blur.applied(); }, 3000));
    blur.setEnabled(false);
    EXPECT_FALSE(blur.applied());
    wl_display_roundtrip(app->display());
    EXPECT_EQ(wl_display_get_error(app->display()), 0);
}
#endif

}
}
