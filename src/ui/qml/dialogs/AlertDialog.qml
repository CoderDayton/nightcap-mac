// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

DialogFrame {
    id: dialog

    readonly property var choices: dialog.session.buttons

    title: dialog.session.heading
    accent: alertTone.Kirigami.Theme.neutralTextColor

    actions: [
        Item {
            id: alertTone

            Layout.fillWidth: true
        },
        Repeater {
            model: dialog.choices.length

            delegate: PushButton {
                required property int index
                readonly property int choice: dialog.choices.length - 1 - index

                text: dialog.choices[choice]
                primary: choice === 0
                focus: choice === 0
                onClicked: dialog.session.choose(choice)
            }
        }
    ]
}
