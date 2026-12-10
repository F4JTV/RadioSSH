// AccountDialog.qml - one account of the server: who may use it, how it
// logs in, what it runs.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    property var a: blank()
    function blank() {
        return { "name": "", "enabled": true, "callsigns": "", "hasPassword": false, "keys": [],
                 "systemUser": "", "shell": "", "workingDirectory": "" }
    }
    property bool isNew: true

    function edit(name) {
        isNew = (name === "")
        a = isNew ? blank() : app.account(name)
        title = isNew ? qsTr("New account") : qsTr("Account %1").arg(name)
        pw1.text = ""
        pw2.text = ""
        newKey.text = ""
        open()
    }
    function reload() { if (!isNew) a = app.account(a.name) }
    function apply() {
        var why = app.saveAccount(a)
        if (why !== "") { window.inform(qsTr("Account"), why); return false }
        isNew = false
        return true
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(window.width - 16, 620)
    height: Math.min(window.height - 16, 760)
    modal: true
    background: Rectangle {
        color: window.theme.panel
        radius: 6
        border.color: window.theme.line
    }
    closePolicy: Popup.CloseOnEscape

    contentItem: Flickable {
        id: flick
        clip: true
        contentWidth: width
        contentHeight: col.height + 8
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        ColumnLayout {
            id: col
            width: flick.width - 12
            spacing: 8
            Field {
                label: qsTr("Name")
                TextField {
                    width: parent.width
                    text: dialog.a.name
                    readOnly: !dialog.isNew
                    inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    onTextEdited: dialog.a.name = text
                }
            }
            WrapSwitch {
                text: qsTr("Enabled")
                checked: dialog.a.enabled
                onToggled: dialog.a.enabled = checked
            }
            Field {
                label: qsTr("Callsigns allowed")
                UpperField {
                    text: dialog.a.callsigns
                    onTextEdited: dialog.a.callsigns = text
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: window.theme.muted
                text: qsTr("CALL-* allows every SSID, * allows anybody. On the air the link layer gives the callsign; "
                           + "over TCP the client states it.")
            }
            Field {
                visible: app.platform !== "windows"
                label: qsTr("System user")
                TextField {
                    width: parent.width
                    text: dialog.a.systemUser
                    inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    onTextEdited: dialog.a.systemUser = text
                }
            }
            Field {
                label: qsTr("Shell")
                TextField {
                    width: parent.width
                    text: dialog.a.shell
                    onTextEdited: dialog.a.shell = text
                }
            }
            Field {
                label: qsTr("Start directory")
                TextField {
                    width: parent.width
                    text: dialog.a.workingDirectory
                    onTextEdited: dialog.a.workingDirectory = text
                }
            }

            SectionTitle { text: qsTr("Password") }
            Label {
                text: dialog.a.hasPassword ? qsTr("A password is set. Only a verifier is stored, never the password.")
                                           : qsTr("No password.")
                color: window.theme.muted
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Field {
                label: qsTr("New password")
                TextField { id: pw1; width: parent.width; echoMode: TextInput.Password }
            }
            Field {
                label: qsTr("Again")
                TextField { id: pw2; width: parent.width; echoMode: TextInput.Password }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Remove the password")
                    flat: true
                    enabled: dialog.a.hasPassword
                    onClicked: { var why = app.clearAccountPassword(dialog.a.name); if (why !== "") window.inform(qsTr("Account"), why); dialog.reload() }
                }
                Button {
                    text: qsTr("Set the password")
                    enabled: pw1.text !== ""
                    onClicked: {
                        if (pw1.text !== pw2.text) { window.inform(qsTr("Password"), qsTr("The two entries differ.")); return }
                        if (dialog.isNew && !dialog.apply()) return
                        var why = app.setAccountPassword(dialog.a.name, pw1.text)
                        if (why !== "") { window.inform(qsTr("Password"), why); return }
                        pw1.text = ""
                        pw2.text = ""
                        dialog.reload()
                    }
                }
            }

            SectionTitle { text: qsTr("Station keys") }
            Repeater {
                model: dialog.a.keys
                delegate: RowLayout {
                    Layout.fillWidth: true
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label { text: modelData.fingerprint; font.family: app.monoFamily; font.pixelSize: 12; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
                        Label { text: modelData.comment; color: window.theme.muted; font.pixelSize: 12 }
                    }
                    Button {
                        text: qsTr("Remove")
                        flat: true
                        onClicked: { app.removeAccountKey(dialog.a.name, index); dialog.reload() }
                    }
                }
            }
            TextArea {
                id: newKey
                Layout.fillWidth: true
                wrapMode: TextEdit.WrapAnywhere
                font.family: app.monoFamily
                font.pixelSize: 12
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button { text: qsTr("Paste"); flat: true; onClicked: newKey.text = app.clipboardText() }
                Button {
                    text: qsTr("Add the key")
                    enabled: newKey.text.trim() !== ""
                    onClicked: {
                        if (dialog.isNew && !dialog.apply()) return
                        var why = app.addAccountKey(dialog.a.name, newKey.text)
                        if (why !== "") { window.inform(qsTr("Key"), why); return }
                        newKey.text = ""
                        dialog.reload()
                    }
                }
            }
        }
    }

    footer: DialogButtonBox {
        Button { text: qsTr("Close"); DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
        AccentButton { text: qsTr("Save"); DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
    onAccepted: if (!apply()) open()
}
