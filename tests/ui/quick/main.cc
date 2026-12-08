// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QQuickWindow>
#include <QtQuickTest/quicktest.h>

#include "app/identity.h"
#include "ui/quick/harness.h"

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    nightcap::ui::ChooseControlsStyle();
    nightcap::ui::testing::Setup setup;
    return quick_test_main_with_setup(argc, argv, "nightcap_ui", NIGHTCAP_UI_QUICK_TESTS, &setup);
}
