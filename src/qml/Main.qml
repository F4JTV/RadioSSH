// Main.qml - the window: a navigation rail and the pages on a wide screen,
// a drawer and the pages on a phone.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Window

ApplicationWindow {
    id: window
    visible: true
    width: 1200
    height: 780
    minimumWidth: 360
    minimumHeight: 520
    title: (app.sessionBusy ? app.sessionTitle + " - " : "") + "RadioSSH " + app.version
    visibility: android ? Window.FullScreen : Window.AutomaticVisibility

    readonly property bool android: app.platform === "android"
    readonly property bool wide: width >= 820

    // ---- themes -------------------------------------------------------------
    // The four looks of the suite.  Dark: an instrument chassis with the
    // amber of a VFO dial.  Light: for a screen in sunlight.  Red: the
    // night, every colour a shade of red.  Amber: dim light.  The terminal
    // has its own colours in each.
    readonly property var themes: ({
        "dark": { "material": Material.Dark, "light": false,
            "chassis": "#131A21", "panel": "#1B242D", "line": "#2C3944", "ink": "#DCE3E8",
            "muted": "#7C8C99", "accent": "#E8A33D", "onAccent": "#131A21", "ok": "#5FB47E",
            "alert": "#D9534F", "warn": "#D9A441", "tx": "#E8A33D", "rx": "#5FB47E",
            "termBg": "#0D1216", "termFg": "#D8DEE3", "termCursor": "#E8A33D", "termSel": "#3A5268", "termMono": false },
        "light": { "material": Material.Light, "light": true,
            "chassis": "#F5F2EA", "panel": "#FFFFFF", "line": "#8F8778", "ink": "#14191E",
            "muted": "#4E555C", "accent": "#8A4F04", "onAccent": "#FFFFFF", "ok": "#1F6B41",
            "alert": "#A3211B", "warn": "#8A5A00", "tx": "#8A4F04", "rx": "#1F6B41",
            "termBg": "#FBFAF6", "termFg": "#14191E", "termCursor": "#8A4F04", "termSel": "#C9D9EC", "termMono": false },
        "red": { "material": Material.Dark, "light": false,
            "chassis": "#0A0000", "panel": "#160000", "line": "#3A0A0A", "ink": "#FF4A4A",
            "muted": "#A33A3A", "accent": "#FF2A2A", "onAccent": "#0A0000", "ok": "#FF6B6B",
            "alert": "#FF1A1A", "warn": "#E04040", "tx": "#FF7070", "rx": "#FF4D4D",
            "termBg": "#050000", "termFg": "#FF4040", "termCursor": "#FF2A2A", "termSel": "#4A0A0A", "termMono": true },
        "amber": { "material": Material.Dark, "light": false,
            "chassis": "#100C00", "panel": "#1A1400", "line": "#3D2E00", "ink": "#FFB84D",
            "muted": "#A07A30", "accent": "#FFB000", "onAccent": "#100C00", "ok": "#FFD166",
            "alert": "#FF6A00", "warn": "#E69500", "tx": "#FFD166", "rx": "#FFB000",
            "termBg": "#0A0700", "termFg": "#FFB000", "termCursor": "#FFD166", "termSel": "#4A3600", "termMono": true }
    })
    readonly property string themeName: (app.config.ui && themes[app.config.ui.theme]) ? app.config.ui.theme : "dark"
    readonly property var theme: themes[themeName]
    Material.theme: theme.material
    Material.primary: theme.panel
    Material.accent: theme.accent
    Material.background: theme.chassis
    Material.foreground: theme.ink
    color: theme.chassis

    function elev(n) { return app.flatRendering ? 0 : n }
    function levelColour(level) {
        if (level === "tx") return theme.tx
        if (level === "rx" || level === "ok") return theme.rx
        if (level === "error") return theme.alert
        if (level === "warn") return theme.warn
        return theme.muted
    }

    // ---- pages ---------------------------------------------------------------------
    readonly property var pages: {
        var p = [ { "key": "terminal", "title": qsTr("Terminal") },
                  { "key": "connections", "title": qsTr("Connections") } ]
        if (app.hasServer) p.push({ "key": "server", "title": qsTr("Server") })
        p.push({ "key": "keys", "title": qsTr("Keys") })
        p.push({ "key": "settings", "title": qsTr("Settings") })
        p.push({ "key": "log", "title": qsTr("Log") })
        return p
    }
    property int pageIndex: 0
    readonly property int pageCount: pages.length
    function show(key) {
        for (var i = 0; i < pages.length; ++i) if (pages[i].key === key) { pageIndex = i; return }
    }

    // ---- dialogs ---------------------------------------------------------------------
    MessageDialog { id: message }
    HostKeyDialog { id: hostKeyDialog }
    SecretDialog { id: secretDialog }
    ProfileDialog { id: profileDialog }
    AccountDialog { id: accountDialog }

    function inform(title, text) { message.ask(title, text, false, null) }
    function confirm(title, text, action) { message.ask(title, text, true, action) }

    // Connect to a saved profile, asking for a password or passphrase first
    // when the profile needs one.
    function connectTo(id) {
        var kind = app.profileSecret(id)
        var go = function(secret) {
            var why = app.connectProfile(id, secret)
            if (why !== "") inform(qsTr("Connect"), why)
            else show("terminal")
        }
        if (kind === "") go("")
        else secretDialog.ask(kind, app.profile(id).name, go)
    }

    Connections {
        target: app
        function onAnnounce(title, text) { window.inform(title, text) }
        function onHostKeyQuestion(identity, fingerprint, keyType, changed, ssh) {
            hostKeyDialog.ask(identity, fingerprint, keyType, changed, ssh)
        }
        function onAttention() { if (!window.android && !window.active) window.alert(0) }
        function onBell() { if (!window.android && !window.active) window.alert(0) }
    }

    // ---- header: the front panel ----------------------------------------------------------
    header: ToolBar {
        Material.background: window.theme.panel
        Material.elevation: window.elev(4)
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: window.wide ? 12 : 2
            anchors.rightMargin: 6
            spacing: window.wide ? 14 : 8
            ToolButton {
                visible: !window.wide
                onClicked: drawer.open()
                LineIcon { anchors.centerIn: parent; kind: "menu" }
            }
            Label {
                text: window.wide ? "RADIOSSH" : window.pages[window.pageIndex].title
                font.family: window.wide ? app.monoFamily : window.font.family
                font.pixelSize: window.wide ? 18 : 16
                font.bold: true
                font.letterSpacing: window.wide ? 3 : 0
                color: window.theme.accent
                elide: Text.ElideRight
                Layout.fillWidth: !window.wide
            }
            Led {
                text: window.wide ? qsTr("MODEM") : "M"
                level: app.modemState === "running" ? "on" : app.modemState === "stopped" ? "off" : "warn"
                ToolTip.visible: modemHover.hovered
                ToolTip.text: app.modemState === "running" ? app.modemDescription : qsTr("Modem %1").arg(app.modemState)
                HoverHandler { id: modemHover }
            }
            Led {
                text: app.ptt ? "TX" : "RX"
                level: app.ptt ? "error" : app.dcd ? "on" : "off"
                visible: app.modemState === "running"
            }
            Led {
                text: window.wide ? qsTr("SESSION") : "S"
                level: app.sessionActive ? "on" : app.sessionBusy ? "warn" : "off"
            }
            Led {
                visible: app.hasServer && app.serverRunning
                text: window.wide ? qsTr("SERVER %1").arg(app.serverSessions.length) : "SV"
                level: app.serverSessions.length > 0 ? "on" : "warn"
            }
            Label {
                visible: window.wide
                text: app.statusText
                elide: Text.ElideRight
                color: window.theme.muted
                Layout.fillWidth: true
            }
            Button {
                text: app.modemState === "running" ? qsTr("Stop modem") : qsTr("Start modem")
                visible: window.wide || app.modemState !== "running"
                enabled: app.modemState === "running" || app.modemState === "stopped"
                flat: true
                onClicked: app.modemState === "running" ? app.stopModem() : app.startModem()
            }
        }
    }

    // ---- navigation ------------------------------------------------------------------------
    Drawer {
        id: drawer
        width: Math.min(window.width * 0.75, 300)
        height: window.height
        interactive: !window.wide
        Material.background: window.theme.panel
        ColumnLayout {
            anchors.fill: parent
            spacing: 0
            Label {
                text: "RADIOSSH"
                font.family: app.monoFamily
                font.bold: true
                font.pixelSize: 20
                font.letterSpacing: 3
                color: window.theme.accent
                Layout.margins: 16
            }
            Label {
                text: app.myCall
                font.family: app.monoFamily
                color: window.theme.muted
                Layout.leftMargin: 16
                Layout.bottomMargin: 12
            }
            Repeater {
                model: window.pages
                delegate: ItemDelegate {
                    text: modelData.title
                    Layout.fillWidth: true
                    highlighted: index === window.pageIndex
                    onClicked: { window.pageIndex = index; drawer.close() }
                }
            }
            Item { Layout.fillHeight: true }
            Label {
                text: "RadioSSH " + app.version + " · Dire Wolf " + app.direwolfVersion
                font.pixelSize: 11
                color: window.theme.muted
                Layout.margins: 16
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // The rail, on a wide screen.
        Rectangle {
            visible: window.wide
            Layout.fillHeight: true
            Layout.preferredWidth: 168
            color: window.theme.panel
            ColumnLayout {
                anchors.fill: parent
                anchors.topMargin: 8
                spacing: 2
                Repeater {
                    model: window.pages
                    delegate: ItemDelegate {
                        Layout.fillWidth: true
                        highlighted: index === window.pageIndex
                        onClicked: window.pageIndex = index
                        contentItem: RowLayout {
                            spacing: 10
                            Rectangle {
                                width: 4; height: 22; radius: 2
                                color: index === window.pageIndex ? window.theme.accent : "transparent"
                            }
                            Label {
                                text: modelData.title
                                font.bold: index === window.pageIndex
                                color: index === window.pageIndex ? window.theme.ink : window.theme.muted
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
                Item { Layout.fillHeight: true }
                Label {
                    text: app.myCall
                    font.family: app.monoFamily
                    font.bold: true
                    color: window.theme.accent
                    Layout.leftMargin: 14
                }
                Label {
                    text: "v" + app.version + " · DW " + app.direwolfVersion
                    font.pixelSize: 11
                    color: window.theme.muted
                    Layout.leftMargin: 14
                    Layout.bottomMargin: 10
                }
            }
        }
        Rectangle { visible: window.wide; Layout.fillHeight: true; width: 1; color: window.theme.line }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: window.pageIndex
            Repeater {
                model: window.pages
                delegate: Loader {
                    // Every page stays loaded: the terminal keeps its view,
                    // the forms keep what is being edited.
                    active: true
                    source: {
                        switch (modelData.key) {
                        case "terminal": return "TerminalPage.qml"
                        case "connections": return "ConnectionsPage.qml"
                        case "server": return "ServerPage.qml"
                        case "keys": return "KeysPage.qml"
                        case "settings": return "SettingsPage.qml"
                        default: return "LogPage.qml"
                        }
                    }
                }
            }
        }
    }
}
