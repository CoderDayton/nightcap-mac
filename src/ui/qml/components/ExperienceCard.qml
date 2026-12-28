// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// One experience or place file: its picture, its name, when it was last touched, Launch. An experience's card also
// opens its details.
Rectangle {
    id: card

    property string name: ""
    property string detail: ""
    // "Public" or "Private", over the picture.
    property string badge: ""
    // A public experience's numbers.
    property string stats: ""
    // The folder of a place file.
    property string note: ""
    property string thumbnail: ""
    property bool thumbnailLoading: false
    property bool busy: false
    property string tip: ""
    property bool inspectable: false
    readonly property bool lit: card.inspectable && (hover.hovered || card.activeFocus)
    signal launched
    signal inspected

    implicitHeight: content.implicitHeight + Style.unit * 4
    radius: Style.radius + 2
    // Over a picture it carries the window color, as cards do, so the picture stays faint behind it.
    color: Style.overPicture
        ? Qt.alpha(Qt.tint(Kirigami.Theme.backgroundColor, Qt.alpha(Kirigami.Theme.textColor, card.lit ? 0.09 : 0.04)),
                   Style.surface)
        : Qt.alpha(Kirigami.Theme.textColor, card.lit ? 0.08 : 0.04)
    border.width: 1
    border.color: card.lit ? Qt.alpha(Style.accentInk, 0.7) : Qt.alpha(Kirigami.Theme.textColor, 0.1)
    activeFocusOnTab: card.inspectable
    Accessible.role: Accessible.ListItem
    Accessible.name: card.name
    Accessible.onPressAction: {
        if (card.inspectable)
            card.inspected()
    }
    Keys.onReturnPressed: card.inspected()
    Keys.onEnterPressed: card.inspected()

    Behavior on border.color {
        ColorAnimation { duration: Style.fast }
    }

    HoverHandler {
        id: hover

        enabled: card.inspectable
        cursorShape: Qt.PointingHandCursor
    }
    // Under the content, so Launch keeps its own clicks.
    MouseArea {
        anchors.fill: parent
        enabled: card.inspectable
        onClicked: card.inspected()
    }

    ColumnLayout {
        id: content

        anchors.fill: parent
        anchors.margins: Style.unit * 2
        spacing: Style.unit * 2

        ExperienceArt {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round((card.width - Style.unit * 4) * 9 / 16)
            name: card.name
            thumbnail: card.thumbnail
            loading: card.thumbnailLoading

            Rectangle {
                visible: card.badge !== ""
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: Style.unit * 1.5
                width: badgeText.implicitWidth + Style.unit * 3
                height: badgeText.implicitHeight + Style.unit
                radius: height / 2
                color: Qt.rgba(0, 0, 0, 0.55)

                Text {
                    id: badgeText

                    anchors.centerIn: parent
                    text: card.badge
                    font.pixelSize: Style.textSmall
                    font.weight: Font.DemiBold
                    color: "white"
                }
            }
            // On the picture, so a public card stands no taller than its neighbors.
            Rectangle {
                objectName: "experienceNumbers"
                visible: card.stats !== ""
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: Style.unit * 1.5
                width: Math.min(numbers.implicitWidth + Style.unit * 3, parent.width - anchors.margins * 2)
                height: numbers.implicitHeight + Style.unit
                radius: height / 2
                color: Qt.rgba(0, 0, 0, 0.6)

                Text {
                    id: numbers

                    anchors.centerIn: parent
                    width: parent.width - Style.unit * 3
                    text: card.stats
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: Style.textSmall
                    color: "white"
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Style.unit
            spacing: Style.unit * 2

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.alignment: Qt.AlignVCenter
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
                Layout.alignment: Qt.AlignVCenter
                text: qsTr("Launch")
                glyph: "play"
                tip: card.tip
                enabled: !card.busy
                Accessible.name: qsTr("Launch %1").arg(card.name)
                onClicked: card.launched()
            }
        }
    }
}
