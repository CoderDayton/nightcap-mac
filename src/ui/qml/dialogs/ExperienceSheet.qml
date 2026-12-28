// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// What Roblox knows about one experience, with Launch.
Sheet {
    id: sheet

    property Desktop desktop: null
    // ExperiencesController.details().
    property var info: ({})
    property bool blocked: false
    property string tip: ""
    signal launched(string key)

    function show(details) {
        if (details.key === undefined)
            return
        sheet.info = details
        body.contentY = 0
        sheet.open()
    }

    preferredWidth: Style.px(500)
    heading: sheet.info.name ?? ""

    Flickable {
        id: body

        Layout.fillWidth: true
        // Scrolls where the window is too short for all of it.
        Layout.preferredHeight: Math.min(column.implicitHeight, (sheet.parent?.height ?? 600) - Style.px(170))
        contentWidth: width
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        QQC2.ScrollBar.vertical: Scroller {}

        ColumnLayout {
            id: column

            width: body.width
            spacing: Style.unit * 3

            ExperienceArt {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredHeight: Math.min(Style.px(190), Math.round(column.width * 9 / 16))
                Layout.preferredWidth: Math.round(Layout.preferredHeight * 16 / 9)
                name: sheet.info.name ?? ""
                thumbnail: sheet.info.thumbnail ?? ""
            }
            GridLayout {
                objectName: "experienceStats"
                visible: (sheet.info.stats?.length ?? 0) > 0
                Layout.fillWidth: true
                columns: 3
                columnSpacing: Style.unit * 2
                rowSpacing: Style.unit * 2
                uniformCellWidths: true

                Repeater {
                    model: sheet.info.stats ?? []

                    Rectangle {
                        id: tile

                        required property var modelData

                        Layout.fillWidth: true
                        implicitHeight: figures.implicitHeight + Style.unit * 4
                        radius: Style.radius
                        color: Qt.alpha(Kirigami.Theme.textColor, 0.05)

                        Column {
                            id: figures

                            anchors.centerIn: parent
                            width: parent.width - Style.unit * 3

                            Text {
                                width: parent.width
                                text: tile.modelData.value
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignHCenter
                                font.pixelSize: Style.textTitle
                                font.weight: Font.Bold
                                color: Kirigami.Theme.textColor
                            }
                            Text {
                                width: parent.width
                                text: tile.modelData.label
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignHCenter
                                font.pixelSize: Style.textSmall
                                color: Qt.alpha(Kirigami.Theme.textColor, Style.muted)
                            }
                        }
                    }
                }
            }
            Words {
                Layout.fillWidth: true
                text: sheet.info.description || qsTr("No description")
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                font.pixelSize: Style.textBody
                opacity: sheet.info.description ? 1 : Style.muted
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 3
                columnSpacing: Style.unit * 3
                rowSpacing: 0

                Repeater {
                    model: (sheet.info.facts ?? []).concat(sheet.info.ids ?? [])

                    // Each entry is three cells of the grid: label, value, and copy for the IDs.
                    Repeater {
                        id: fact

                        required property var modelData
                        required property int index
                        readonly property bool copyable: fact.index >= (sheet.info.facts?.length ?? 0)

                        model: 3

                        Loader {
                            id: cell

                            required property int index

                            // The last column takes the slack, so copy sits beside its value.
                            Layout.fillWidth: cell.index === 2
                            Layout.preferredHeight: Style.px(24)
                            sourceComponent: cell.index < 2 ? words : fact.copyable ? copy : none

                            Component {
                                id: words

                                Text {
                                    text: cell.index === 0 ? fact.modelData.label : fact.modelData.value
                                    elide: Text.ElideRight
                                    verticalAlignment: Text.AlignVCenter
                                    font.pixelSize: Style.textSmall
                                    color: Qt.alpha(Kirigami.Theme.textColor, cell.index === 0 ? Style.muted : 1)
                                }
                            }
                            Component {
                                id: copy

                                Item {
                                    PushButton {
                                        anchors.verticalCenter: parent.verticalCenter
                                        implicitWidth: Style.px(24)
                                        implicitHeight: Style.px(24)
                                        quiet: true
                                        glyph: "copy"
                                        tip: qsTr("Copy")
                                        Accessible.name: qsTr("Copy %1").arg(fact.modelData.label)
                                        onClicked: sheet.desktop.copy(fact.modelData.value)
                                    }
                                }
                            }
                            Component {
                                id: none

                                Item {}
                            }
                        }
                    }
                }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 2

        LinkButton {
            objectName: "experienceWebPage"
            visible: (sheet.info.page ?? "") !== ""
            text: qsTr("Open its Roblox page")
            onClicked: sheet.desktop.openUrl(sheet.info.page)
        }
        Item {
            Layout.fillWidth: true
        }
        PushButton {
            text: qsTr("Close")
            onClicked: sheet.close()
        }
        PushButton {
            objectName: "sheetLaunch"
            text: qsTr("Launch")
            glyph: "play"
            tip: sheet.tip
            enabled: !sheet.blocked && sheet.info.openable === true
            onClicked: {
                sheet.launched(sheet.info.key)
                sheet.close()
            }
        }
    }
}
