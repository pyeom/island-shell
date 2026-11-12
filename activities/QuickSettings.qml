pragma ComponentBehavior: Bound

import QtQuick
import IslandShell

// Quick settings. Right click on the island or `islandctl quick`;
// `islandctl quick network` opens the network page.
Activity {
    id: root

    property bool open: false
    // The detail view to open on: "", "network" or "bluetooth".
    property string page: ""

    name: "quicksettings"
    priority: 1000
    modal: true
    active: open

    // An open panel switches to the page.
    signal pageRequested(string page)

    onDismissRequested: open = false

    property Connections _control: Connections {
        target: ShellControl
        function onQuickSettingsRequested() {
            root.page = ""
            root.open = !root.open
        }
        function onQuickSettingsPageRequested(page: string) {
            root.page = page
            root.pageRequested(page)
            root.open = true
        }
    }

    expanded: Component {
        QuickSettingsPanel {
            id: quickPanel
            devicePicker: root.page
            onClose: root.open = false
            Connections {
                target: root
                function onPageRequested(page: string) {
                    quickPanel.devicePicker = page
                }
            }
        }
    }
}
