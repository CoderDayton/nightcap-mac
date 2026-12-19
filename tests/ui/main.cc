// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QGuiApplication>

#include <gtest/gtest.h>

int main(int argc, char** argv) {
    // NIGHTCAP_WAYLAND_TEST=1 keeps the session's own platform, for the tests that need a real compositor.
    if (qEnvironmentVariableIsEmpty("NIGHTCAP_WAYLAND_TEST")) qputenv("QT_QPA_PLATFORM", "offscreen");
    ::testing::InitGoogleTest(&argc, argv);
    QGuiApplication application(argc, argv);
    return RUN_ALL_TESTS();
}
