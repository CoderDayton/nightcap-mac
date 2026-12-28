// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

CardSlotBase {
    id: slot

    readonly property var kinds: ({
            "settings": plain,
            "font": font,
            "cursors": cursors,
            "sounds": sounds,
            "app_icon": appIcon,
            "themes": themes,
            "background": background,
            "surface": surface,
            "links": links,
            "studio_links": studioLinks,
            "launch": launchOptions,
            "presence": presence,
            "templates": templates,
            "audio": audio,
            "gpu": gpu,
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
        id: font

        FontCard {
            owner: slot
        }
    }
    Component {
        id: cursors

        CursorsCard {
            owner: slot
        }
    }
    Component {
        id: sounds

        SoundsCard {
            owner: slot
        }
    }
    Component {
        id: appIcon

        AppIconCard {
            owner: slot
        }
    }
    Component {
        id: themes

        ThemeCard {
            owner: slot
        }
    }
    Component {
        id: background

        BackgroundCard {
            owner: slot
        }
    }
    Component {
        id: surface

        SurfaceCard {
            owner: slot
        }
    }
    Component {
        id: links

        LinksCard {
            owner: slot
        }
    }
    Component {
        id: studioLinks

        LinksCard {
            owner: slot
            studio: true
        }
    }
    Component {
        id: launchOptions

        LaunchOptionsCard {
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
        id: audio

        AudioCard {
            owner: slot
        }
    }
    Component {
        id: gpu

        GpuCard {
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
