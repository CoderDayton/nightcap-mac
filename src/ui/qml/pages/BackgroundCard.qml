// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

// The background's settings, and why the chosen picture or scene isn't shown when it can't be. Each kind's own rows
// show only with that background.
SettingsCard {
    id: card

    readonly property BackgroundController background: card.backend.background
    // Why a chosen scene can't show, or "".
    readonly property string sceneProblem: {
        const kind = card.backend.config.item("launcher.background")
        if (kind === null || kind.choice !== "scene")
            return ""
        if (!card.backend.scenes)
            return qsTr("This build of Nightcap has no scenes.")
        if (card.GraphicsInfo.api !== GraphicsInfo.Software)
            return ""
        if (card.backend.gpuFailed)
            return qsTr("The graphics card couldn't start for the launcher, so it draws on the CPU and can't show scenes.")
        const renderer = card.backend.config.item("launcher.renderer")
        return renderer !== null && renderer.choice === "cpu"
            ? qsTr("Scenes draw on the GPU. Set Rendering to Automatic or GPU, then reopen the launcher.")
            : qsTr("The launcher is drawing on the CPU. The scene shows the next time it opens.")
    }

    hidesInactive: true
    trail: [
        MessageLine {
            objectName: "backgroundProblem"
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 2
            visible: card.background.problem !== ""
            text: card.background.problem
            tone: "warn"
        },
        MessageLine {
            objectName: "sceneProblem"
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 2
            visible: card.sceneProblem !== ""
            text: card.sceneProblem
            tone: "warn"
        }
    ]
}
