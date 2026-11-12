pragma ComponentBehavior: Bound

import QtQuick
import IslandShell

// Network management inside quick settings, in place of nmtui: Ethernet,
// Wi-Fi and VPN at a glance, and pages to edit a saved profile (name,
// autoconnect, Wi-Fi password, IPv4/IPv6, DNS), list every saved profile,
// set the computer name and join a hidden network.
Item {
    id: root

    // "main" | "edit" | "saved" | "hidden"
    property string page: "main"
    property string editPath: ""
    property var history: []
    property real maxHeight: 460

    readonly property var ethernet: Network.devices.filter(d => d.type === "ethernet")
    readonly property var vpns: Network.connections.filter(c => c.type === "vpn")
    readonly property string title: page === "saved" ? qsTr("Saved connections")
                                  : page === "hidden" ? qsTr("Hidden network")
                                  : page === "edit" ? (profileAt(editPath).id || qsTr("Connection"))
                                  : qsTr("Network")

    function profileAt(path: string): var {
        return Network.connections.find(c => c.path === path) || {}
    }

    function go(next: string, path: string) {
        history = history.concat([{ page: page, path: editPath }])
        editPath = path || ""
        page = next
    }

    // Back one page; false on the first one.
    function back(): bool {
        if (history.length === 0)
            return false
        const last = history[history.length - 1]
        history = history.slice(0, -1)
        page = last.page
        editPath = last.path
        return true
    }

    // The profile a wired device uses: its active one, else a saved
    // Ethernet profile bound to it or to no interface.
    function wiredProfile(device: var): string {
        const active = Network.connections.find(c => c.activePath !== "" && c.activePath === device.activePath)
        if (active)
            return active.path
        const saved = Network.connections.find(c => c.type === "ethernet"
                                               && (c.device === device.interface || !c.device))
        return saved ? saved.path : ""
    }

    function speedText(mbps: int): string {
        return mbps >= 1000 ? qsTr("%1 Gb/s").arg(+(mbps / 1000).toFixed(1)) : qsTr("%1 Mb/s").arg(mbps)
    }

    function wiredStatus(device: var): string {
        switch (device.state) {
        case "connected": {
            const parts = []
            if (device.speed > 0)
                parts.push(speedText(device.speed))
            if (device.ip4)
                parts.push(device.ip4.split("/")[0])
            return parts.length ? parts.join("  ·  ") : qsTr("Connected")
        }
        case "connecting": return qsTr("Connecting…")
        case "disconnecting": return qsTr("Disconnecting…")
        case "unavailable": return qsTr("Cable unplugged")
        case "unmanaged": return qsTr("Not managed by NetworkManager")
        case "failed": return qsTr("Couldn't connect")
        default: return qsTr("Disconnected")
        }
    }

    function typeIcon(type: string): string {
        return type === "wifi" ? "network-wireless-symbolic"
             : type === "vpn" ? "network-vpn-symbolic"
             : "network-wired-symbolic"
    }

    function typeLabel(type: string): string {
        return type === "wifi" ? qsTr("Wi-Fi") : type === "ethernet" ? qsTr("Ethernet")
             : type === "vpn" ? qsTr("VPN") : qsTr("Other")
    }

    implicitHeight: Math.min(pages.implicitHeight, maxHeight)
    Component.onCompleted: Network.setWatching(true)
    Component.onDestruction: Network.setWatching(false)

    // ---- Building blocks ---------------------------------------------------

    component SectionLabel: Text {
        leftPadding: 4
        topPadding: 8
        bottomPadding: 2
        color: Theme.secondaryForeground
        font.pixelSize: 11
        font.weight: Font.DemiBold
    }

    component Toggle: Rectangle {
        id: toggle
        property bool checked: false
        property bool busy: false
        signal toggled()

        width: 36
        height: 20
        radius: 10
        opacity: enabled ? 1 : 0.4
        color: checked ? Theme.accent : Qt.rgba(1, 1, 1, 0.18)
        Behavior on color { ColorAnimation { duration: 150 } }
        Rectangle {
            width: 16
            height: 16
            radius: 8
            y: 2
            x: toggle.checked ? toggle.width - width - 2 : 2
            color: "white"
            opacity: toggle.busy ? 0.6 : 1
            Behavior on x { NumberAnimation { duration: 150; easing.type: Easing.OutCubic } }
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: toggle.toggled()
        }
    }

    component NetRow: Rectangle {
        id: row
        property string icon
        property string title
        property string subtitle
        property bool bold: false
        property bool chevron: false
        property bool clickable: true
        default property alias trailing: trail.data
        signal clicked()

        width: parent ? parent.width : 0
        height: 44
        radius: 12
        color: clickable && rowArea.containsMouse ? Qt.rgba(1, 1, 1, 0.1) : Qt.rgba(1, 1, 1, 0.04)

        MouseArea {
            id: rowArea
            anchors.fill: parent
            hoverEnabled: true
            enabled: row.clickable
            cursorShape: Qt.PointingHandCursor
            onClicked: row.clicked()
        }
        IconImage {
            id: rowIcon
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            source: Icons.source(row.icon)
            size: 16
        }
        Column {
            anchors.left: rowIcon.right
            anchors.leftMargin: 12
            anchors.right: trail.left
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            Text {
                width: parent.width
                text: row.title
                elide: Text.ElideRight
                color: Theme.foreground
                font.pixelSize: 12
                font.weight: row.bold ? Font.DemiBold : Font.Normal
            }
            Text {
                width: parent.width
                visible: text !== ""
                text: row.subtitle
                elide: Text.ElideRight
                color: Theme.secondaryForeground
                font.pixelSize: 10
            }
        }
        Row {
            id: trail
            anchors.right: parent.right
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8
            IconImage {
                anchors.verticalCenter: parent.verticalCenter
                visible: row.chevron
                source: Icons.source("go-next-symbolic")
                size: 10
            }
        }
    }

    component Field: Column {
        id: field
        property string label
        property string placeholder
        property bool password: false
        property alias text: input.text
        property alias input: input
        signal accepted()

        width: parent ? parent.width : 0
        spacing: 4
        Text {
            visible: field.label !== ""
            leftPadding: 4
            text: field.label
            color: Theme.secondaryForeground
            font.pixelSize: 11
        }
        Rectangle {
            width: parent.width
            height: 34
            radius: 10
            color: input.activeFocus ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.08)
            border.width: input.activeFocus ? 1 : 0
            border.color: Qt.rgba(1, 1, 1, 0.25)
            TextInput {
                id: input
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                verticalAlignment: TextInput.AlignVCenter
                echoMode: field.password ? TextInput.Password : TextInput.Normal
                color: Theme.foreground
                selectionColor: Theme.accent
                font.pixelSize: 12
                clip: true
                selectByMouse: true
                onAccepted: field.accepted()
                Keys.onEscapePressed: root.back()
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !input.text
                    text: field.placeholder
                    color: Qt.rgba(1, 1, 1, 0.35)
                    font: input.font
                }
            }
        }
    }

    component Segmented: Rectangle {
        id: seg
        property var options: [] // [{ value, label }]
        property string value
        signal picked(string value)

        width: parent ? parent.width : 0
        height: 32
        radius: 16
        color: Qt.rgba(1, 1, 1, 0.08)
        Row {
            anchors.fill: parent
            anchors.margins: 3
            Repeater {
                model: seg.options
                delegate: Rectangle {
                    id: option
                    required property var modelData
                    readonly property bool current: modelData.value === seg.value
                    width: parent.width / seg.options.length
                    height: parent.height
                    radius: height / 2
                    color: current ? Qt.rgba(1, 1, 1, 0.2) : "transparent"
                    Behavior on color { ColorAnimation { duration: 150 } }
                    Text {
                        anchors.centerIn: parent
                        text: option.modelData.label
                        color: option.current ? Theme.foreground : Theme.secondaryForeground
                        font.pixelSize: 11
                        font.weight: option.current ? Font.DemiBold : Font.Normal
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: seg.picked(option.modelData.value)
                    }
                }
            }
        }
    }

    component InfoLine: Row {
        id: info
        property string label
        property string value
        visible: value !== ""
        width: parent ? parent.width : 0
        spacing: 8
        Text {
            width: 90
            text: info.label
            color: Theme.secondaryForeground
            font.pixelSize: 11
        }
        TextEdit {
            width: parent.width - 98
            text: info.value
            readOnly: true
            selectByMouse: true
            wrapMode: TextEdit.Wrap
            color: Theme.foreground
            selectionColor: Theme.accent
            font.pixelSize: 11
            font.features: { "tnum": 1 }
        }
    }

    component ErrorText: Text {
        visible: text !== ""
        width: parent ? parent.width : 0
        leftPadding: 4
        wrapMode: Text.Wrap
        color: Theme.danger
        font.pixelSize: 11
    }

    // ---- Pages -------------------------------------------------------------

    Flickable {
        id: flick
        anchors.fill: parent
        contentHeight: pages.implicitHeight
        clip: contentHeight > height
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds

        Loader {
            id: pages
            width: flick.width
            sourceComponent: root.page === "edit" ? editPage
                           : root.page === "saved" ? savedPage
                           : root.page === "hidden" ? hiddenPage
                           : mainPage
            onSourceComponentChanged: flick.contentY = 0
        }
    }

    Component {
        id: mainPage
        Column {
            spacing: 6

            // Ethernet.
            SectionLabel {
                visible: root.ethernet.length > 0
                text: qsTr("Ethernet")
            }
            Repeater {
                model: root.ethernet
                delegate: NetRow {
                    id: wired
                    required property var modelData
                    readonly property string profile: root.wiredProfile(modelData)
                    readonly property bool up: modelData.state === "connected" || modelData.state === "connecting"
                    icon: "network-wired-symbolic"
                    title: modelData.connection || modelData.interface
                    subtitle: root.wiredStatus(modelData)
                    bold: modelData.state === "connected"
                    chevron: profile !== ""
                    clickable: profile !== ""
                    onClicked: root.go("edit", profile)
                    Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: wired.up
                        busy: wired.modelData.state === "connecting" || wired.modelData.state === "disconnecting"
                        enabled: wired.modelData.state !== "unavailable" && wired.modelData.state !== "unmanaged"
                        onToggled: wired.up ? Network.disconnectDevice(wired.modelData.path)
                                            : Network.connectDevice(wired.modelData.path)
                    }
                }
            }

            // Wi-Fi.
            Item {
                visible: Network.hasWifi
                width: parent.width
                height: wifiLabel.height
                SectionLabel {
                    id: wifiLabel
                    text: qsTr("Wi-Fi")
                }
                Toggle {
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    anchors.bottom: parent.bottom
                    checked: Network.wifiEnabled
                    onToggled: Network.setWifiEnabled(!Network.wifiEnabled)
                }
            }
            Loader {
                width: parent.width
                active: Network.hasWifi
                visible: active
                sourceComponent: WifiList {
                    onEditRequested: ssid => {
                        const profile = Network.connections.find(c => c.type === "wifi" && c.ssid === ssid)
                        if (profile)
                            root.go("edit", profile.path)
                    }
                    onHiddenRequested: root.go("hidden", "")
                }
            }

            // VPN.
            SectionLabel {
                visible: root.vpns.length > 0
                text: qsTr("VPN")
            }
            Repeater {
                model: root.vpns
                delegate: NetRow {
                    id: vpn
                    required property var modelData
                    icon: "network-vpn-symbolic"
                    title: modelData.id
                    subtitle: modelData.active ? qsTr("Connected") : qsTr("Disconnected")
                    bold: modelData.active
                    chevron: true
                    onClicked: root.go("edit", modelData.path)
                    Toggle {
                        anchors.verticalCenter: parent.verticalCenter
                        checked: vpn.modelData.active
                        onToggled: vpn.modelData.active ? Network.deactivate(vpn.modelData.activePath)
                                                        : Network.activate(vpn.modelData.path)
                    }
                }
            }

            Text {
                visible: root.ethernet.length === 0 && !Network.hasWifi
                width: parent.width
                leftPadding: 4
                topPadding: 6
                text: Network.available ? qsTr("No network devices") : qsTr("NetworkManager is not running")
                color: Theme.secondaryForeground
                font.pixelSize: 12
            }

            ErrorText {
                // WifiList shows its own errors.
                text: Network.hasWifi ? "" : Network.lastError
            }

            Item { width: 1; height: 4 }

            NetRow {
                icon: "view-list-symbolic"
                title: qsTr("Saved connections")
                subtitle: (Network.hostname ? Network.hostname + "  ·  " : "")
                          + qsTr("%n profile(s)", "", Network.connections.length)
                chevron: true
                onClicked: root.go("saved", "")
            }
        }
    }

    Component {
        id: savedPage
        Column {
            spacing: 6

            Repeater {
                model: Network.connections
                delegate: NetRow {
                    required property var modelData
                    icon: root.typeIcon(modelData.type)
                    title: modelData.id
                    subtitle: [root.typeLabel(modelData.type)]
                              .concat(modelData.ssid && modelData.ssid !== modelData.id ? [modelData.ssid] : [])
                              .concat(modelData.device ? [modelData.device] : [])
                              .concat(modelData.active ? [qsTr("Connected")] : [])
                              .concat(modelData.autoconnect ? [] : [qsTr("Manual")])
                              .join("  ·  ")
                    bold: modelData.active
                    chevron: true
                    onClicked: root.go("edit", modelData.path)
                }
            }
            Text {
                visible: Network.connections.length === 0
                leftPadding: 4
                text: qsTr("No saved connections")
                color: Theme.secondaryForeground
                font.pixelSize: 12
            }

            SectionLabel { text: qsTr("Computer name") }
            Row {
                width: parent.width
                spacing: 8
                Field {
                    id: hostname
                    width: parent.width - saveName.width - 8
                    text: Network.hostname
                    placeholder: qsTr("Computer name")
                    onAccepted: if (saveName.visible) Network.setHostname(text)
                }
                IconButton {
                    id: saveName
                    anchors.bottom: parent.bottom
                    height: 34
                    opacity: hostname.text.trim() !== "" && hostname.text.trim() !== Network.hostname ? 1 : 0.4
                    text: qsTr("Save")
                    onClicked: {
                        if (opacity === 1)
                            Network.setHostname(hostname.text)
                    }
                }
            }
            ErrorText { text: Network.lastError }
        }
    }

    Component {
        id: hiddenPage
        Column {
            id: hiddenForm
            spacing: 10
            function join() {
                if (ssid.text.trim() === "")
                    return
                Network.connectHidden(ssid.text.trim(), hiddenPassword.text)
                root.back()
            }
            Field {
                id: ssid
                label: qsTr("Network name (SSID)")
                Component.onCompleted: input.forceActiveFocus()
                onAccepted: hiddenPassword.input.forceActiveFocus()
            }
            Field {
                id: hiddenPassword
                label: qsTr("Password")
                placeholder: qsTr("Empty for an open network")
                password: true
                onAccepted: hiddenForm.join()
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                IconButton {
                    height: 32
                    text: qsTr("Cancel")
                    onClicked: root.back()
                }
                IconButton {
                    height: 32
                    text: qsTr("Connect")
                    highlighted: ssid.text.trim() !== ""
                    onClicked: hiddenForm.join()
                }
            }
        }
    }

    Component {
        id: editPage
        Column {
            id: editor

            readonly property var initial: Network.connectionSettings(root.editPath)
            readonly property var profile: root.profileAt(root.editPath)
            readonly property var device: profile.active
                ? (Network.devices.find(d => d.activePath === profile.activePath) || null) : null
            readonly property bool isVpn: initial.type === "vpn"
            property bool autoconnect: initial.autoconnect !== false
            property string ipv4Method: initial.ipv4Method || "auto"
            property string ipv6Method: initial.ipv6Method || "auto"
            property bool confirmForget: false
            property bool saving: false
            property string error: ""

            readonly property var methods: [
                { value: "auto", label: qsTr("Automatic") },
                { value: "manual", label: qsTr("Manual") },
                { value: "disabled", label: qsTr("Off") }
            ]

            function fields(): var {
                return {
                    id: name.text, autoconnect: autoconnect, password: wifiPassword.text,
                    ipv4Method: ipv4Method, ipv4Address: ipv4Address.text,
                    ipv4Gateway: ipv4Gateway.text, ipv4Dns: ipv4Dns.text,
                    ipv6Method: ipv6Method, ipv6Address: ipv6Address.text,
                    ipv6Gateway: ipv6Gateway.text, ipv6Dns: ipv6Dns.text
                }
            }

            // Changes NetworkManager applies only on the next activation.
            function needsReconnect(f: var): bool {
                return ["password", "ipv4Method", "ipv4Address", "ipv4Gateway", "ipv4Dns",
                        "ipv6Method", "ipv6Address", "ipv6Gateway", "ipv6Dns"]
                    .some(k => (f[k] || "") !== (initial[k] || ""))
            }

            function save() {
                const f = fields()
                error = Network.saveConnection(root.editPath, f)
                if (error === "")
                    saving = true
                reconnect = profile.active && needsReconnect(f)
            }
            property bool reconnect: false

            spacing: 10

            Connections {
                target: Network
                function onSaveFinished(ok: bool, message: string) {
                    if (!editor.saving)
                        return
                    editor.saving = false
                    if (!ok) {
                        editor.error = message
                        return
                    }
                    if (editor.reconnect)
                        Network.activate(root.editPath, editor.device ? editor.device.path : "")
                    root.back()
                }
            }

            Text {
                visible: Object.keys(editor.initial).length === 0
                leftPadding: 4
                text: qsTr("This connection no longer exists")
                color: Theme.secondaryForeground
                font.pixelSize: 12
            }

            // Live state of the connection.
            Rectangle {
                visible: editor.device !== null
                width: parent.width
                height: infoColumn.implicitHeight + 20
                radius: 12
                color: Qt.rgba(1, 1, 1, 0.05)
                Column {
                    id: infoColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 10
                    anchors.leftMargin: 12
                    spacing: 3
                    InfoLine { label: qsTr("Device"); value: editor.device ? editor.device.interface : "" }
                    InfoLine {
                        label: qsTr("Speed")
                        value: editor.device && editor.device.speed > 0 ? root.speedText(editor.device.speed) : ""
                    }
                    InfoLine { label: qsTr("IPv4"); value: editor.device ? editor.device.ip4 : "" }
                    InfoLine { label: qsTr("IPv6"); value: editor.device ? editor.device.ip6 : "" }
                    InfoLine { label: qsTr("Gateway"); value: editor.device ? editor.device.gateway : "" }
                    InfoLine { label: qsTr("DNS"); value: editor.device ? editor.device.dns : "" }
                    InfoLine { label: qsTr("MAC"); value: editor.device ? editor.device.hwAddress : "" }
                }
            }

            Field {
                id: name
                visible: Object.keys(editor.initial).length > 0
                label: qsTr("Name")
                text: editor.initial.id || ""
                onAccepted: editor.save()
            }

            NetRow {
                visible: Object.keys(editor.initial).length > 0
                icon: "media-playlist-repeat-symbolic"
                title: qsTr("Connect automatically")
                clickable: false
                Toggle {
                    anchors.verticalCenter: parent.verticalCenter
                    checked: editor.autoconnect
                    onToggled: editor.autoconnect = !editor.autoconnect
                }
            }

            Field {
                id: wifiPassword
                visible: editor.initial.type === "wifi" && editor.initial.secured === true
                label: qsTr("Password")
                placeholder: qsTr("Unchanged")
                password: true
                onAccepted: editor.save()
            }

            // IPv4.
            SectionLabel { visible: !editor.isVpn && name.visible; text: qsTr("IPv4") }
            Segmented {
                visible: !editor.isVpn && name.visible
                options: editor.methods
                value: editor.ipv4Method
                onPicked: v => {
                    editor.ipv4Method = v
                    // Start from what the network handed out.
                    if (v === "manual" && editor.device && ipv4Address.text === "") {
                        ipv4Address.text = editor.device.ip4
                        if (ipv4Gateway.text === "" && editor.device.gateway.indexOf(":") < 0)
                            ipv4Gateway.text = editor.device.gateway
                    }
                }
            }
            Row {
                visible: !editor.isVpn && editor.ipv4Method === "manual"
                width: parent.width
                spacing: 8
                Field {
                    id: ipv4Address
                    width: (parent.width - 8) / 2
                    label: qsTr("Address/prefix")
                    placeholder: "192.168.1.5/24"
                    text: editor.initial.ipv4Address || ""
                    onAccepted: editor.save()
                }
                Field {
                    id: ipv4Gateway
                    width: (parent.width - 8) / 2
                    label: qsTr("Gateway")
                    placeholder: "192.168.1.1"
                    text: editor.initial.ipv4Gateway || ""
                    onAccepted: editor.save()
                }
            }
            Field {
                id: ipv4Dns
                visible: !editor.isVpn && name.visible && editor.ipv4Method !== "disabled"
                label: qsTr("DNS servers")
                placeholder: editor.ipv4Method === "auto" ? qsTr("From the network") : "1.1.1.1, 9.9.9.9"
                text: editor.initial.ipv4Dns || ""
                onAccepted: editor.save()
            }

            // IPv6.
            SectionLabel { visible: !editor.isVpn && name.visible; text: qsTr("IPv6") }
            Segmented {
                visible: !editor.isVpn && name.visible
                options: editor.methods
                value: editor.ipv6Method
                onPicked: v => editor.ipv6Method = v
            }
            Row {
                visible: !editor.isVpn && editor.ipv6Method === "manual"
                width: parent.width
                spacing: 8
                Field {
                    id: ipv6Address
                    width: (parent.width - 8) / 2
                    label: qsTr("Address/prefix")
                    placeholder: "fd00::5/64"
                    text: editor.initial.ipv6Address || ""
                    onAccepted: editor.save()
                }
                Field {
                    id: ipv6Gateway
                    width: (parent.width - 8) / 2
                    label: qsTr("Gateway")
                    placeholder: "fd00::1"
                    text: editor.initial.ipv6Gateway || ""
                    onAccepted: editor.save()
                }
            }
            Field {
                id: ipv6Dns
                visible: !editor.isVpn && name.visible && editor.ipv6Method !== "disabled"
                label: qsTr("DNS servers")
                placeholder: editor.ipv6Method === "auto" ? qsTr("From the network") : "2606:4700:4700::1111"
                text: editor.initial.ipv6Dns || ""
                onAccepted: editor.save()
            }

            ErrorText { text: editor.error }
            Text {
                visible: editor.profile.active === true && editor.error === "" && name.visible
                width: parent.width
                leftPadding: 4
                wrapMode: Text.Wrap
                text: qsTr("Saving address or DNS changes reconnects to apply them.")
                color: Qt.rgba(1, 1, 1, 0.35)
                font.pixelSize: 10
            }

            Item {
                visible: name.visible
                width: parent.width
                height: 32
                Row {
                    spacing: 8
                    IconButton {
                        height: 32
                        text: editor.profile.active ? qsTr("Disconnect") : qsTr("Connect")
                        onClicked: editor.profile.active ? Network.deactivate(editor.profile.activePath)
                                                         : Network.activate(root.editPath)
                    }
                    IconButton {
                        id: forgetButton
                        height: 32
                        text: editor.confirmForget ? qsTr("Forget it?") : qsTr("Forget")
                        color: editor.confirmForget ? Theme.danger
                             : hovered ? Qt.rgba(1, 1, 1, 0.16) : Qt.rgba(1, 1, 1, 0.1)
                        onClicked: {
                            if (!editor.confirmForget) {
                                editor.confirmForget = true
                                return
                            }
                            Network.forget(root.editPath)
                            root.back()
                        }
                    }
                }
                IconButton {
                    anchors.right: parent.right
                    height: 32
                    highlighted: true
                    text: editor.saving ? qsTr("Saving…") : qsTr("Save")
                    onClicked: editor.save()
                }
            }
        }
    }
}
