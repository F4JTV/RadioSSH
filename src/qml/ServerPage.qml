// ServerPage.qml - this station as a server: its state, the sessions open
// on it, the accounts, and its settings.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    property var cfg: ({})
    property bool dirty: false

    function load() {
        cfg = JSON.parse(JSON.stringify(app.config))
        dirty = false
        settingsForm.active = false
        settingsForm.active = true
    }
    function changed() { dirty = true }
    function save() {
        var why = app.saveConfig(cfg)
        if (why !== "") { window.inform(qsTr("Server"), why); return }
        dirty = false
    }
    Component.onCompleted: load()
    Connections {
        target: app
        function onConfigChanged() { if (!page.dirty) page.load() }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: column.height + 24
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: column
            x: 12
            y: 12
            width: flick.width - 24
            spacing: 12

            // ---- state ----------------------------------------------------------------
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    width: parent.width
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        Led {
                            text: app.serverRunning ? qsTr("LISTENING AS %1").arg(app.serverCallsign) : qsTr("STOPPED")
                            level: app.serverRunning ? (app.modemState === "running" ? "on" : "warn") : "off"
                        }
                        Item { Layout.fillWidth: true }
                        AccentButton {
                            text: app.serverRunning ? qsTr("Stop the server") : qsTr("Start the server")
                            onClicked: {
                                if (app.serverRunning) { app.stopServer(); return }
                                var why = app.startServer()
                                if (why !== "") window.inform(qsTr("Server"), why)
                            }
                        }
                    }
                    Label {
                        visible: app.serverRunning && app.modemState !== "running"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: window.theme.warn
                        text: qsTr("The modem is not running: the server answers radio calls once it is.")
                    }
                    Label {
                        visible: app.serverTcp !== ""
                        text: qsTr("Also on TCP %1").arg(app.serverTcp)
                        color: window.theme.muted
                    }
                    Label { text: qsTr("Host key"); color: window.theme.muted }
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: app.serverFingerprint
                            font.family: app.monoFamily
                            wrapMode: Text.WrapAnywhere
                            Layout.fillWidth: true
                        }
                        Button { text: qsTr("Copy"); flat: true; onClicked: app.copyText(app.serverFingerprint) }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: window.theme.muted
                        text: qsTr("Clients see this fingerprint the first time they connect: tell them, on the air or by "
                                   + "phone, so they can check it.")
                    }
                    Label {
                        visible: app.runningAsRoot
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: window.theme.warn
                        text: qsTr("Running as root: each account must name the system user its shell runs as.")
                    }
                }
            }

            // ---- sessions -----------------------------------------------------------------
            SectionTitle { text: qsTr("Sessions (%1)").arg(app.serverSessions.length) }
            Label {
                visible: app.serverSessions.length === 0
                text: qsTr("Nobody connected.")
                color: window.theme.muted
            }
            Repeater {
                model: app.serverSessions
                delegate: Card {
                    Layout.fillWidth: true
                    RowLayout {
                        width: parent.width
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                text: modelData.peer + (modelData.user ? "  →  " + modelData.user : "")
                                font.family: app.monoFamily
                                font.bold: true
                            }
                            Label {
                                text: modelData.kind + " · " + modelData.mode + " · " + qsTr("since %1").arg(modelData.since)
                                      + " · " + qsTr("in %1 B, out %2 B").arg(modelData.bytesIn).arg(modelData.bytesOut)
                                font.pixelSize: 12
                                color: window.theme.muted
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                        Button {
                            text: qsTr("Disconnect")
                            onClicked: window.confirm(qsTr("Disconnect"), qsTr("Close the session of %1?").arg(modelData.peer),
                                                      function() { app.kickSession(index) })
                        }
                    }
                }
            }

            // ---- accounts ---------------------------------------------------------------
            RowLayout {
                Layout.fillWidth: true
                SectionTitle { text: qsTr("Accounts") }
                AccentButton { text: qsTr("Add"); onClicked: accountDialog.edit("") }
            }
            Label {
                visible: app.accounts.length === 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: window.theme.muted
                text: qsTr("No account: nobody can log in.  An account names the callsigns allowed to use it, and a "
                           + "password, a station key (the client's public key, from its Keys page), or both.")
            }
            Repeater {
                model: app.accounts
                delegate: Card {
                    Layout.fillWidth: true
                    RowLayout {
                        width: parent.width
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label { text: modelData.name + (modelData.enabled ? "" : qsTr(" (disabled)")); font.bold: true }
                            Label {
                                text: (modelData.callsigns !== "" ? modelData.callsigns : qsTr("no callsign allowed"))
                                      + " · " + (modelData.hasPassword ? qsTr("password") : qsTr("no password"))
                                      + " · " + qsTr("%n key(s)", "", modelData.keys.length)
                                      + (modelData.systemUser !== "" ? " · " + qsTr("runs as %1").arg(modelData.systemUser) : "")
                                font.pixelSize: 12
                                color: window.theme.muted
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                        Button {
                            text: qsTr("Delete")
                            flat: true
                            onClicked: window.confirm(qsTr("Delete"), qsTr("Delete the account %1?").arg(modelData.name), function() {
                                var why = app.deleteAccount(modelData.name)
                                if (why !== "") window.inform(qsTr("Accounts"), why)
                            })
                        }
                        Button { text: qsTr("Edit"); onClicked: accountDialog.edit(modelData.name) }
                    }
                }
            }

            // ---- settings --------------------------------------------------------------------
            SectionTitle { text: qsTr("Server settings") }
            Loader {
                id: settingsForm
                Layout.fillWidth: true
                sourceComponent: Card {
                    ColumnLayout {
                        width: parent.width
                        spacing: 8
                        Field {
                            label: qsTr("Server callsign")
                            UpperField {
                                text: page.cfg.server.callsign
                                onTextEdited: { page.cfg.server.callsign = text; page.changed() }
                            }
                        }
                        WrapSwitch {
                            text: qsTr("Start the server with the program")
                            checked: page.cfg.server.enabled
                            onToggled: { page.cfg.server.enabled = checked; page.changed() }
                        }
                        WrapSwitch {
                            text: qsTr("Offer clear-text shells")
                            checked: page.cfg.server.allow_shell
                            onToggled: { page.cfg.server.allow_shell = checked; page.changed() }
                        }
                        Field {
                            label: qsTr("Shell program")
                            TextField {
                                width: parent.width
                                text: page.cfg.server.shell
                                onTextEdited: { page.cfg.server.shell = text; page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("Welcome text")
                            TextField {
                                width: parent.width
                                text: page.cfg.server.banner
                                onTextEdited: { page.cfg.server.banner = text; page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("Sessions at once")
                            SpinBox { from: 1; to: 16; value: page.cfg.server.max_sessions; onValueModified: { page.cfg.server.max_sessions = value; page.changed() } }
                        }
                        Field {
                            label: qsTr("Idle timeout (min, 0 = none)")
                            SpinBox { from: 0; to: 1440; editable: true; value: page.cfg.server.idle_minutes; onValueModified: { page.cfg.server.idle_minutes = value; page.changed() } }
                        }
                        Field {
                            label: qsTr("Output gathered (ms)")
                            SpinBox { from: 0; to: 5000; stepSize: 50; editable: true; value: page.cfg.server.output_delay_ms; onValueModified: { page.cfg.server.output_delay_ms = value; page.changed() } }
                        }
                        WrapSwitch {
                            text: qsTr("Allow compression")
                            checked: page.cfg.server.allow_compression
                            onToggled: { page.cfg.server.allow_compression = checked; page.changed() }
                        }

                        SectionTitle { text: qsTr("SSH relay") }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            color: window.theme.warn
                            text: qsTr("Relays the SSH mode to an SSH daemon. Encrypted: not for amateur frequencies.")
                        }
                        WrapSwitch {
                            text: qsTr("Relay SSH sessions")
                            checked: page.cfg.server.allow_ssh
                            onToggled: { page.cfg.server.allow_ssh = checked; page.changed() }
                        }
                        Field {
                            label: qsTr("sshd address")
                            TextField { width: parent.width; text: page.cfg.server.ssh_host; onTextEdited: { page.cfg.server.ssh_host = text; page.changed() } }
                        }
                        Field {
                            label: qsTr("sshd port")
                            SpinBox { from: 1; to: 65535; editable: true; value: page.cfg.server.ssh_port; onValueModified: { page.cfg.server.ssh_port = value; page.changed() } }
                        }
                        Field {
                            label: qsTr("Callsigns allowed")
                            UpperField {
                                text: page.cfg.server.ssh_callsigns.join(", ")
                                onTextEdited: { page.cfg.server.ssh_callsigns = text.split(/[,\s]+/).filter(function(s) { return s !== "" }); page.changed() }
                            }
                        }

                        SectionTitle { text: qsTr("TCP (HAMNET, LAN)") }
                        WrapSwitch {
                            text: qsTr("Also listen on TCP")
                            checked: page.cfg.server.tcp_enabled
                            onToggled: { page.cfg.server.tcp_enabled = checked; page.changed() }
                        }
                        Field {
                            label: qsTr("Address")
                            TextField { width: parent.width; text: page.cfg.server.tcp_address; onTextEdited: { page.cfg.server.tcp_address = text; page.changed() } }
                        }
                        Field {
                            label: qsTr("Port")
                            SpinBox { from: 1; to: 65535; editable: true; value: page.cfg.server.tcp_port; onValueModified: { page.cfg.server.tcp_port = value; page.changed() } }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Item { Layout.fillWidth: true }
                            Button { text: qsTr("Revert"); enabled: page.dirty; onClicked: page.load() }
                            AccentButton { text: qsTr("Save"); enabled: page.dirty; onClicked: page.save() }
                        }
                    }
                }
            }
        }
    }
}
