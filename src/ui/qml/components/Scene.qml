// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.kirigami as Kirigami

// A built-in animated scene, drawn on the GPU at half the item's resolution and scaled up, or in full for thin lines.
// Time moves only while `playing`, at up to 30 frames a second, and not at all when the desktop turns animations off;
// stopped, nothing is drawn again.
ShaderEffect {
    id: effect

    // launcher.background_scene's choice, which names the shader in scenes/.
    required property string scene
    property bool playing: false
    property real radius: 0
    // Seconds; starts past the opening so a held frame already shows the scene in motion.
    property real time: 20
    readonly property size area: Qt.size(effect.width, effect.height)

    fragmentShader: "qrc:/nightcap/scenes/%1.frag.qsb".arg(effect.scene)
    layer.enabled: true
    layer.smooth: true
    // Starlight's characters blur into each other when scaled.
    readonly property int shrink: effect.scene === "starlight" ? 1 : 2
    layer.textureSize: Qt.size(Math.ceil(effect.width / effect.shrink), Math.ceil(effect.height / effect.shrink))

    Timer {
        id: clock

        property real last: 0

        interval: 33
        repeat: true
        running: effect.playing && Kirigami.Units.longDuration > 0
        onRunningChanged: clock.last = Date.now()
        // By the clock, so a late tick doesn't slow the scene; a long stall moves it on at most a tenth of a second.
        onTriggered: {
            const now = Date.now()
            effect.time += Math.min(now - clock.last, 100) / 1000
            clock.last = now
        }
    }
}
