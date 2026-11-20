// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Loader {
    id: slot

    required property string cardId
    required property string kind
    required property string title
    required property string description
    required property SettingItem switchItem
    required property RecordList rows
    property Backend backend: null
    readonly property var kinds: ({
            "settings": plain,
            "sky": sky,
            "font": font,
            "presence": presence,
            "templates": templates,
            "fleasion": fleasion,
            "audio": audio,
            "storage": storage,
            "logs": logs,
            "updates": updates
        })

    function flash(key: string) {
        (slot.item as SettingsCard)?.flash(key)
    }

    Layout.fillWidth: true
    sourceComponent: slot.kinds[slot.kind] ?? plain

    Component {
        id: plain

        SettingsCard {
            owner: slot
        }
    }
    Component {
        id: sky

        SkyCard {
            owner: slot
        }
    }
    Component {
        id: font

        FontCard {
            owner: slot
        }
    }
    Component {
        id: presence

        PresenceCard {
            owner: slot
        }
    }
    Component {
        id: templates

        TemplatesCard {
            owner: slot
        }
    }
    Component {
        id: fleasion

        FleasionCard {
            owner: slot
        }
    }
    Component {
        id: audio

        AudioCard {
            owner: slot
        }
    }
    Component {
        id: storage

        StorageCard {
            owner: slot
        }
    }
    Component {
        id: logs

        LogsCard {
            owner: slot
        }
    }
    Component {
        id: updates

        UpdatesCard {
            owner: slot
        }
    }
}
