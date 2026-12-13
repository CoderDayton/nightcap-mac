// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// A picture file as one button the width of a dropdown: its thumbnail and name, or a prompt while none is set.
// The dialog picks it; nobody types a picture's path.
RowLayout {
    id: picture

    required property SettingItem item
    property string label: ""
    readonly property string path: picture.item.value ?? ""
    readonly property string name: picture.path.substring(picture.path.lastIndexOf("/") + 1)

    spacing: Style.unit

    T.AbstractButton {
        id: button

        objectName: "pictureButton"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: Style.control
        leftPadding: Style.unit * 1.5
        rightPadding: Style.unit * 2.5
        text: picture.path !== "" ? picture.name : qsTr("Choose a picture…")
        font.pixelSize: Style.textBody
        opacity: button.enabled ? 1 : Style.dim
        Accessible.name: picture.path !== "" ? qsTr("%1: %2, choose another").arg(picture.label, picture.name)
            : qsTr("Choose a picture for %1").arg(picture.label)
        QQC2.ToolTip.visible: button.hovered && picture.path !== ""
        QQC2.ToolTip.text: picture.path
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        Keys.onReturnPressed: button.clicked()
        Keys.onEnterPressed: button.clicked()
        onClicked: picker.active = true

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }

        contentItem: RowLayout {
            spacing: Style.unit * 2

            // A small crop of the picture, read at its drawn size. A file that is gone shows a warning instead; the
            // card says why.
            Rectangle {
                visible: picture.item.present
                Layout.preferredWidth: Style.px(28)
                Layout.preferredHeight: Style.px(20)
                radius: 3
                color: Qt.alpha(Kirigami.Theme.textColor, Style.fill)
                clip: true

                Image {
                    anchors.fill: parent
                    // Escaped per segment: a name with # or % is still one file.
                    source: picture.item.present
                        ? "file://" + picture.path.split("/").map(encodeURIComponent).join("/") : ""
                    // Fixed, not the laid-out size: a zero size before layout would decode the whole picture.
                    sourceSize: Qt.size(Style.px(28) * 2, Style.px(20) * 2)
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    cache: false
                }
            }
            Glyph {
                visible: !picture.item.present
                name: picture.path === "" ? "plus" : "warn"
                size: 14
                opacity: Style.muted
            }
            Text {
                Layout.fillWidth: true
                text: button.text
                font: button.font
                color: Kirigami.Theme.textColor
                opacity: picture.path !== "" ? 1 : Style.muted
                verticalAlignment: Text.AlignVCenter
                // The middle goes first, so the extension stays.
                elide: Text.ElideMiddle
            }
        }
        background: Rectangle {
            radius: Style.radiusSmall
            color: Qt.alpha(Kirigami.Theme.textColor, button.hovered ? Style.hover : Style.fill)
            border.width: button.visualFocus ? 2 : 1
            border.color: button.visualFocus ? Kirigami.Theme.highlightColor
                : Qt.alpha(Kirigami.Theme.textColor, Style.hairline)
        }
    }
    PushButton {
        visible: picture.path !== ""
        quiet: true
        glyph: "close"
        tip: qsTr("Clear %1").arg(picture.label)
        onClicked: picture.item.set("")
    }

    Loader {
        id: picker

        active: false
        sourceComponent: SystemFileDialog {
            title: picture.label
            nameFilters: picture.item.fileFilter !== "" ? [picture.item.fileFilter] : []
            Component.onCompleted: open()
            onAccepted: {
                picture.item.set(selectedFile)
                picker.active = false
                button.forceActiveFocus(Qt.OtherFocusReason)
            }
            onRejected: {
                picker.active = false
                button.forceActiveFocus(Qt.OtherFocusReason)
            }
        }
    }
}
