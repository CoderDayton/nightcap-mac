// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Sheet {
    id: sheet

    required property AppInfo app
    required property UpdatesController updates
    required property Desktop desktop

    name: qsTr("About Nightcap")
    preferredWidth: Style.px(420)
    onClosed: sheet.app.dismiss()
    onOpened: sheet.updates.load()

    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 3

        Rectangle {
            implicitWidth: Style.px(44)
            implicitHeight: Style.px(44)
            radius: Style.radius
            color: Qt.alpha(Kirigami.Theme.highlightColor, 0.18)

            Glyph {
                anchors.centerIn: parent
                name: "game"
                size: 24
                color: Kirigami.Theme.highlightColor
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1

            Words {
                text: sheet.app.version
                font.pixelSize: Style.textTitle
                font.weight: Font.DemiBold
                Accessible.role: Accessible.Heading
            }
            NoteLabel {
                text: qsTr("Roblox's Mac client on Linux · Qt %1").arg(sheet.app.qtVersion)
            }
            NoteLabel {
                text: qsTr("Installed Roblox: %1").arg(sheet.updates.installed)
            }
        }
        PushButton {
            quiet: true
            glyph: "close"
            tip: qsTr("Close")
            onClicked: sheet.close()
        }
    }
    Flow {
        Layout.fillWidth: true
        spacing: Style.unit * 2

        PushButton {
            text: qsTr("Copy version")
            tip: qsTr("Copies the version for a bug report")
            onClicked: sheet.app.copyVersion()
        }
        PushButton {
            text: qsTr("Open log folder")
            tip: qsTr("Opens the folder that holds Nightcap's logs")
            onClicked: sheet.app.openLogFolder()
        }
        PushButton {
            text: qsTr("Copy recent log")
            tip: qsTr("Copies the last 200 lines of the newest log")
            enabled: !sheet.app.busy
            onClicked: sheet.app.copyRecentLog()
        }
    }
    MessageLine {
        visible: sheet.app.note !== ""
        text: sheet.app.note
        tone: "good"
    }
    MessageLine {
        visible: sheet.app.error !== ""
        text: sheet.app.error
        tone: "bad"
    }
    Words {
        Layout.fillWidth: true
        text: qsTr("Nightcap is open source. Its licence and the licences of the libraries it uses ship with it. Roblox is a trademark of Roblox Corporation, which does not make or support Nightcap.")
        font.pixelSize: Style.textSmall
        opacity: Style.muted
        wrapMode: Text.Wrap
        lineHeight: 1.25
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: Style.unit * 2

        LinkButton {
            text: qsTr("Source code")
            detail: qsTr("Opens Nightcap's page on GitHub")
            onClicked: sheet.desktop.openUrl("https://github.com/CoderDayton/nightcap")
        }
        LinkButton {
            text: qsTr("Report a problem")
            detail: qsTr("Opens Nightcap's issue list on GitHub")
            onClicked: sheet.desktop.openUrl("https://github.com/CoderDayton/nightcap/issues")
        }
        Item {
            Layout.fillWidth: true
        }
    }
}
