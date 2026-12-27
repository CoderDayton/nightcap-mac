// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// One experience or place file: its picture, its name, when it was last opened, Launch.
Rectangle {
    id: card

    property string name: ""
    property string detail: ""
    // The folder of a place file.
    property string note: ""
    property string thumbnail: ""
    property bool thumbnailLoading: false
    property bool busy: false
    property string tip: ""
    signal launched

    implicitHeight: content.implicitHeight + Style.unit * 4
    radius: Style.radius + 2
    // Over a picture it carries the window color, as cards do, so the picture stays faint behind it.
    color: Style.overPicture
        ? Qt.alpha(Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, 0.04)), Style.surface)
        : Qt.alpha(Kirigami.Theme.textColor, 0.04)
    border.width: 1
    border.color: Qt.alpha(Kirigami.Theme.textColor, 0.1)
    Accessible.role: Accessible.ListItem
    Accessible.name: card.name

    ColumnLayout {
        id: content

        anchors.fill: parent
        anchors.margins: Style.unit * 2
        spacing: Style.unit * 2

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round((card.width - Style.unit * 4) * 9 / 16)
            radius: Style.radius
            color: Qt.alpha(Kirigami.Theme.highlightColor, 0.16)
            Accessible.ignored: true

            Glyph {
                anchors.centerIn: parent
                visible: picture.status !== Image.Ready && !spinner.running
                name: "game"
                size: 32
                color: Style.accentInk
            }
            QQC2.BusyIndicator {
                id: spinner

                anchors.centerIn: parent
                visible: spinner.running
                running: picture.status !== Image.Ready && card.thumbnailLoading
            }
            // A plain Image: the corners are baked into the cached file.
            Image {
                id: picture

                anchors.fill: parent
                visible: picture.status === Image.Ready
                source: card.thumbnail
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
                asynchronous: true
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Style.unit
            spacing: Style.unit * 2

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.alignment: Qt.AlignTop
                spacing: 2

                Words {
                    objectName: "experienceName"
                    Layout.fillWidth: true
                    text: card.name
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    font.pixelSize: Style.textHeading
                    font.weight: Font.DemiBold
                }
                Words {
                    Layout.fillWidth: true
                    text: card.detail
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    font.pixelSize: Style.textSmall
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                }
                Words {
                    visible: card.note !== ""
                    Layout.fillWidth: true
                    text: card.note
                    elide: Text.ElideMiddle
                    maximumLineCount: 1
                    font.pixelSize: Style.textSmall
                    color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                }
            }
            PushButton {
                objectName: "launchExperience"
                Layout.alignment: Qt.AlignTop
                text: qsTr("Launch")
                tip: card.tip
                enabled: !card.busy
                Accessible.name: qsTr("Launch %1").arg(card.name)
                onClicked: card.launched()
            }
        }
    }
}
