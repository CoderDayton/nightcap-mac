// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// An experience's uploaded picture, or else its initial on a color of its own.
Rectangle {
    id: art

    property string name: ""
    property string thumbnail: ""
    property bool loading: false
    readonly property bool pictured: picture.status === Image.Ready
    // The same name always gets the same hue.
    readonly property real hue: {
        let sum = 0
        for (let i = 0; i < art.name.length; ++i)
            sum = (sum * 31 + art.name.charCodeAt(i)) % 360
        return sum / 360
    }
    readonly property bool dark: Kirigami.Theme.backgroundColor.hslLightness < 0.5

    radius: Style.radius
    Accessible.ignored: true
    color: "transparent"
    // Gone under a picture, whose rounded corners would show it.
    gradient: art.pictured ? null : own

    Gradient {
        id: own

        orientation: Gradient.Vertical
        GradientStop { position: 0; color: Qt.hsla(art.hue, 0.34, art.dark ? 0.34 : 0.80, 1) }
        GradientStop { position: 1; color: Qt.hsla((art.hue + 0.09) % 1, 0.30, art.dark ? 0.16 : 0.66, 1) }
    }

    Text {
        anchors.centerIn: parent
        visible: !art.pictured && !spinner.running
        // By code point, so a name that starts with an emoji shows the whole of it.
        text: art.name === "" ? "" : String.fromCodePoint(art.name.codePointAt(0)).toUpperCase()
        font.pixelSize: Math.round(art.height * 0.42)
        font.weight: Font.Bold
        color: Qt.alpha(art.dark ? "white" : "black", 0.55)
    }
    QQC2.BusyIndicator {
        id: spinner

        anchors.centerIn: parent
        width: Math.min(implicitWidth, art.height * 0.7)
        height: width
        visible: spinner.running
        running: !art.pictured && art.loading
    }
    // A plain Image: the corners are baked into the cached file.
    Image {
        id: picture

        anchors.fill: parent
        visible: art.pictured
        source: art.thumbnail
        fillMode: Image.PreserveAspectFit
        smooth: true
        mipmap: true
        asynchronous: true
    }
}
