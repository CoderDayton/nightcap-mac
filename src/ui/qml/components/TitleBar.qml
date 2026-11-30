// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// Nightcap's own title bar over the page area, for desktops that give the launcher none: drag to move,
// double-click to maximize, right-click for the window menu.
Item {
    id: bar

    required property Window target
    // Shows the desktop's own window menu; ours opens when it has none.
    property Desktop desktop: null
    readonly property bool maximized: bar.target.visibility === Window.Maximized

    function toggleMaximized() {
        if (bar.maximized)
            bar.target.showNormal()
        else
            bar.target.showMaximized()
    }

    implicitHeight: Style.px(32)
    Accessible.role: Accessible.TitleBar
    Accessible.name: bar.target.title

    DragHandler {
        target: null
        grabPermissions: PointerHandler.CanTakeOverFromAnything
        onActiveChanged: {
            if (active)
                bar.target.startSystemMove()
        }
    }
    TapHandler {
        acceptedButtons: Qt.LeftButton
        onDoubleTapped: bar.toggleMaximized()
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        // On press: the compositor takes the menu request only with the serial of a pressed button.
        onPressedChanged: {
            if (!pressed || bar.desktop?.showWindowMenu(bar.target))
                return
            menu.x = point.position.x
            menu.y = point.position.y
            menu.open()
        }
    }

    Words {
        anchors.centerIn: parent
        width: Math.min(implicitWidth, bar.width - buttons.width * 2)
        text: bar.target.title
        elide: Text.ElideRight
        font.pixelSize: Style.textSmall
        font.weight: Font.Medium
        color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
    }
    Row {
        id: buttons

        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom

        WindowButton {
            kind: "minimize"
            name: qsTr("Minimize")
            onClicked: bar.target.showMinimized()
        }
        WindowButton {
            kind: bar.maximized ? "restore" : "maximize"
            name: bar.maximized ? qsTr("Restore") : qsTr("Maximize")
            onClicked: bar.toggleMaximized()
        }
        WindowButton {
            kind: "close"
            name: qsTr("Close")
            onClicked: bar.target.close()
        }
    }

    ActionMenu {
        id: menu

        name: qsTr("Window")

        MenuEntry {
            text: qsTr("Minimize")
            onChosen: bar.target.showMinimized()
        }
        MenuEntry {
            text: bar.maximized ? qsTr("Restore") : qsTr("Maximize")
            onChosen: bar.toggleMaximized()
        }
        MenuEntry {
            text: qsTr("Close")
            onChosen: bar.target.close()
        }
    }

    component WindowButton: Rectangle {
        id: button

        // "minimize", "maximize", "restore" or "close".
        property string kind: "close"
        property string name: ""
        readonly property bool closing: button.kind === "close"
        signal clicked

        width: Style.px(46)
        height: parent.height
        color: !hover.hovered ? "transparent"
            : button.closing ? Kirigami.Theme.negativeTextColor
            : Qt.alpha(Kirigami.Theme.textColor, tap.pressed ? 0.16 : 0.09)
        Accessible.role: Accessible.Button
        Accessible.name: button.name
        Accessible.onPressAction: button.clicked()
        QQC2.ToolTip.visible: hover.hovered
        QQC2.ToolTip.text: button.name
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

        HoverHandler {
            id: hover
        }
        TapHandler {
            id: tap

            onTapped: button.clicked()
        }
        Canvas {
            id: glyph

            property color ink: hover.hovered && button.closing ? "white" : Kirigami.Theme.textColor
            property string kind: button.kind

            anchors.centerIn: parent
            width: Style.px(10)
            height: Style.px(10)
            onInkChanged: glyph.requestPaint()
            onKindChanged: glyph.requestPaint()
            onPaint: {
                const c = glyph.getContext("2d")
                const w = glyph.width
                c.reset()
                c.strokeStyle = glyph.ink
                c.lineWidth = Style.px(1.2)
                c.lineCap = "round"
                c.beginPath()
                if (glyph.kind === "minimize") {
                    c.moveTo(0.5, w / 2 + 0.5)
                    c.lineTo(w - 0.5, w / 2 + 0.5)
                } else if (glyph.kind === "maximize") {
                    c.rect(0.75, 0.75, w - 1.5, w - 1.5)
                } else if (glyph.kind === "restore") {
                    c.rect(0.75, w * 0.3, w * 0.7 - 0.75, w * 0.7 - 0.75)
                    c.moveTo(w * 0.3, w * 0.3)
                    c.lineTo(w * 0.3, 0.75)
                    c.lineTo(w - 0.75, 0.75)
                    c.lineTo(w - 0.75, w * 0.7)
                    c.lineTo(w * 0.7, w * 0.7)
                } else {
                    c.moveTo(1, 1)
                    c.lineTo(w - 1, w - 1)
                    c.moveTo(w - 1, 1)
                    c.lineTo(1, w - 1)
                }
                c.stroke()
            }
        }
    }
}
