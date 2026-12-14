// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

// The background's settings, and why the chosen picture isn't shown when it can't be. The picture's own rows show
// only with the Picture background.
SettingsCard {
    id: card

    readonly property BackgroundController background: card.backend.background

    hidesInactive: true
    trail: [
        MessageLine {
            objectName: "backgroundProblem"
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 2
            visible: card.background.problem !== ""
            text: card.background.problem
            tone: "warn"
        }
    ]
}
