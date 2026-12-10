// ProfileDialog.qml - edit one connection.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts

Dialog {
    id: dialog
    property var p: app.newProfile()
    property bool isNew: false

    function edit(profile, fresh) {
        p = JSON.parse(JSON.stringify(profile))
        isNew = fresh
        title = fresh ? qsTr("New connection") : qsTr("Connection")
        form.active = false
        form.active = true
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(window.width - 16, 620)
    height: Math.min(window.height - 16, 720)
    modal: true
    background: Rectangle {
        color: window.theme.panel
        radius: 6
        border.color: window.theme.line
    }
    closePolicy: Popup.CloseOnEscape

    FileDialog {
        id: keyFile
        title: qsTr("SSH private key")
        onAccepted: { dialog.p.ssh_key_file = app.urlToPath(selectedFile.toString()); dialog.pChanged() }
    }

    contentItem: Flickable {
        id: flick
        clip: true
        contentWidth: width
        contentHeight: form.height + 8
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Loader {
            id: form
            width: flick.width - 12
            sourceComponent: ColumnLayout {
                spacing: 8
                Field {
                    label: qsTr("Name")
                    TextField { width: parent.width; text: dialog.p.name; onTextEdited: dialog.p.name = text }
                }
                Field {
                    label: qsTr("Transport")
                    ChoiceBox {
                        entries: [ { "value": "radio", "label": qsTr("Radio (AX.25 through the modem)") },
                                   { "value": "tcp", "label": qsTr("TCP/IP (HAMNET, LAN)") } ]
                        value: dialog.p.transport
                        onPicked: function(v) { dialog.p.transport = v; dialog.pChanged() }
                    }
                }
                Field {
                    visible: dialog.p.transport === "radio"
                    label: qsTr("Server callsign")
                    UpperField { text: dialog.p.server; onTextEdited: dialog.p.server = text }
                }
                Field {
                    visible: dialog.p.transport === "radio"
                    label: qsTr("Digipeaters")
                    UpperField { text: dialog.p.path; onTextEdited: dialog.p.path = text }
                }
                Field {
                    visible: dialog.p.transport === "tcp"
                    label: qsTr("Host")
                    TextField {
                        width: parent.width
                        text: dialog.p.host
                        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase | Qt.ImhUrlCharactersOnly
                        onTextEdited: dialog.p.host = text
                    }
                }
                Field {
                    visible: dialog.p.transport === "tcp"
                    label: qsTr("Port")
                    SpinBox { from: 1; to: 65535; editable: true; value: dialog.p.port; onValueModified: dialog.p.port = value }
                }

                SectionTitle { text: qsTr("Session") }
                Field {
                    label: qsTr("Mode")
                    ChoiceBox {
                        entries: [ { "value": "shell", "label": qsTr("Clear shell (amateur bands)") },
                                   { "value": "ssh", "label": qsTr("Real SSH, encrypted") } ]
                        value: dialog.p.mode
                        onPicked: function(v) { dialog.p.mode = v; dialog.pChanged() }
                    }
                }
                Label {
                    visible: dialog.p.mode === "ssh"
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: window.theme.warn
                    text: qsTr("Encryption is not allowed on amateur frequencies. Use the SSH mode only where it is permitted "
                               + "(other services, authorised networks). The key exchange alone takes tens of seconds at 1200 baud.")
                }
                Label {
                    visible: dialog.p.mode === "ssh" && !app.sshAvailable
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: window.theme.alert
                    text: qsTr("This build has no SSH support.")
                }

                // Clear mode
                Field {
                    visible: dialog.p.mode === "shell"
                    label: qsTr("Account")
                    TextField {
                        width: parent.width
                        text: dialog.p.user
                        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        onTextEdited: dialog.p.user = text
                    }
                }
                Field {
                    visible: dialog.p.mode === "shell"
                    label: qsTr("Log in with")
                    ChoiceBox {
                        entries: [ { "value": "key", "label": qsTr("This station's key (signature)") },
                                   { "value": "password", "label": qsTr("Password (challenge, never sent)") } ]
                        value: dialog.p.auth
                        onPicked: function(v) { dialog.p.auth = v; dialog.pChanged() }
                    }
                }
                WrapSwitch {
                    visible: dialog.p.mode === "shell"
                    text: qsTr("Compress (deflate): about a third of the air time for listings")
                    checked: dialog.p.compression
                    onToggled: dialog.p.compression = checked
                }

                // SSH mode
                Field {
                    visible: dialog.p.mode === "ssh"
                    label: qsTr("SSH user")
                    TextField {
                        width: parent.width
                        text: dialog.p.ssh_user
                        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        onTextEdited: dialog.p.ssh_user = text
                    }
                }
                Field {
                    visible: dialog.p.mode === "ssh"
                    label: qsTr("SSH log in with")
                    ChoiceBox {
                        entries: [ { "value": "password", "label": qsTr("Password") },
                                   { "value": "key", "label": qsTr("Key file") } ]
                        value: dialog.p.ssh_auth
                        onPicked: function(v) { dialog.p.ssh_auth = v; dialog.pChanged() }
                    }
                }
                Field {
                    visible: dialog.p.mode === "ssh" && dialog.p.ssh_auth === "key"
                    label: qsTr("Key file")
                    RowLayout {
                        width: parent.width
                        TextField { Layout.fillWidth: true; text: dialog.p.ssh_key_file; onTextEdited: dialog.p.ssh_key_file = text }
                        Button { text: qsTr("Browse"); onClicked: keyFile.open() }
                        Button { text: qsTr("Mine"); onClicked: { dialog.p.ssh_key_file = app.sshKeyPath; dialog.pChanged() } }
                    }
                }

                SectionTitle { text: qsTr("Terminal") }
                WrapSwitch {
                    text: qsTr("Start in line mode (a whole line per transmission)")
                    checked: dialog.p.line_mode
                    onToggled: dialog.p.line_mode = checked
                }
            }
        }
    }

    footer: DialogButtonBox {
        Button { text: qsTr("Cancel"); DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
        AccentButton { text: qsTr("Save"); DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
    onAccepted: {
        var why = app.saveProfile(dialog.p)
        if (why !== "") {
            window.inform(qsTr("Connection"), why)
            open()
        }
    }
}
