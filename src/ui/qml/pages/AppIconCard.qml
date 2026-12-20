// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

SettingsCard {
    id: card

    // Each side sets its own desktop entry's icon.
    readonly property AppIconController icons: card.backend.side === "studio" ? card.backend.studioIcon
        : card.backend.appIcon

    subtitle: card.backend.side === "studio" ? qsTr("What your app menu and taskbar show for Nightcap Studio")
        : card.owner.description

    lead: [
        Flow {
            Layout.fillWidth: true
            Layout.topMargin: Style.unit * 2
            Layout.bottomMargin: Style.unit * 2
            spacing: Style.unit * 2.5
            Accessible.role: Accessible.List
            Accessible.name: qsTr("App icons")

            Repeater {
                model: card.icons.choices

                T.AbstractButton {
                    id: choice

                    required property var modelData
                    readonly property bool current: card.icons.current === choice.modelData.id

                    width: Style.unit * 22
                    height: Style.unit * 27
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: qsTr("App icon: %1").arg(choice.modelData.name)
                    Accessible.checkable: true
                    Accessible.checked: choice.current
                    Keys.onReturnPressed: choice.clicked()
                    Keys.onEnterPressed: choice.clicked()
                    onClicked: card.icons.choose(choice.modelData.id)

                    background: Rectangle {
                        radius: Style.radiusSmall
                        color: choice.current ? Qt.alpha(Kirigami.Theme.highlightColor, 0.14)
                            : Qt.alpha(Kirigami.Theme.textColor, choice.hovered ? 0.08 : 0)
                        border.width: choice.current || choice.visualFocus ? 2 : 0
                        border.color: Kirigami.Theme.highlightColor
                    }

                    contentItem: ColumnLayout {
                        spacing: Style.unit

                        Image {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: Style.unit * 2
                            Layout.preferredWidth: Style.unit * 15
                            Layout.preferredHeight: Style.unit * 15
                            source: choice.modelData.source
                            sourceSize.width: 128
                            sourceSize.height: 128
                        }
                        Words {
                            Layout.fillWidth: true
                            Layout.leftMargin: Style.unit
                            Layout.rightMargin: Style.unit
                            horizontalAlignment: Text.AlignHCenter
                            text: choice.modelData.name
                            font.pixelSize: Style.textSmall
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }
                        Item {
                            Layout.fillHeight: true
                        }
                    }
                }
            }
        },
        MessageLine {
            visible: card.icons.error !== ""
            text: card.icons.error
            tone: "bad"
            dismissible: true
            onDismissed: card.icons.dismiss()
        }
    ]
}
