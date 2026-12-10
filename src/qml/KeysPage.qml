// KeysPage.qml - this station's key, the servers it trusts, and the SSH key
// of the SSH mode.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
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

            SectionTitle { text: qsTr("This station's key") }
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    width: parent.width
                    spacing: 6
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: window.theme.muted
                        text: qsTr("Logs you in to RadioSSH servers by signature: nothing secret crosses the air. Give the "
                                   + "public key below to the operator of each server (by e-mail, a USB stick...); keep "
                                   + "the private key, in %1, to yourself.").arg(app.configFolder)
                    }
                    Label { text: app.clientFingerprint; font.family: app.monoFamily; font.bold: true; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
                    TextArea {
                        Layout.fillWidth: true
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.WrapAnywhere
                        font.family: app.monoFamily
                        font.pixelSize: 12
                        text: app.clientPublicKey
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Item { Layout.fillWidth: true }
                        Button {
                            text: qsTr("New key")
                            flat: true
                            onClicked: window.confirm(qsTr("New key"),
                                qsTr("Replace this station's key? Every server that knows the old one must be given the new one."),
                                function() { var why = app.regenerateClientKey(); if (why !== "") window.inform(qsTr("Key"), why) })
                        }
                        AccentButton { text: qsTr("Copy the public key"); onClicked: app.copyText(app.clientPublicKey) }
                    }
                }
            }

            SectionTitle { text: qsTr("Known servers") }
            Label {
                visible: app.knownServers.length === 0
                text: qsTr("None yet: a server's key is recorded the first time you accept it.")
                color: window.theme.muted
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Repeater {
                model: app.knownServers
                delegate: Card {
                    Layout.fillWidth: true
                    RowLayout {
                        width: parent.width
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label { text: modelData.identity; font.family: app.monoFamily; font.bold: true }
                            Label { text: modelData.fingerprint; font.family: app.monoFamily; font.pixelSize: 12; color: window.theme.muted; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
                        }
                        Button {
                            text: qsTr("Forget")
                            flat: true
                            onClicked: window.confirm(qsTr("Forget"), qsTr("Forget the key of %1? It will be asked again at the next connection.").arg(modelData.identity),
                                                      function() { app.removeKnownServer(modelData.identity) })
                        }
                    }
                }
            }

            SectionTitle { text: qsTr("SSH key (SSH mode)"); visible: app.sshAvailable }
            Card {
                visible: app.sshAvailable
                Layout.fillWidth: true
                ColumnLayout {
                    width: parent.width
                    spacing: 6
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: window.theme.muted
                        text: qsTr("An Ed25519 key in OpenSSH format for the SSH mode: add the public part to "
                                   + "~/.ssh/authorized_keys on the server. libssh %1.").arg(app.sshVersion)
                    }
                    Label { text: app.sshKeyPath; font.family: app.monoFamily; font.pixelSize: 12; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
                    TextArea {
                        visible: app.sshPublicKey !== ""
                        Layout.fillWidth: true
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.WrapAnywhere
                        font.family: app.monoFamily
                        font.pixelSize: 12
                        text: app.sshPublicKey
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Item { Layout.fillWidth: true }
                        Button {
                            text: app.sshPublicKey === "" ? qsTr("Generate") : qsTr("Generate again")
                            flat: app.sshPublicKey !== ""
                            onClicked: {
                                var go = function() { var why = app.generateSshKey(); if (why !== "") window.inform(qsTr("SSH key"), why) }
                                if (app.sshPublicKey === "") go()
                                else window.confirm(qsTr("SSH key"), qsTr("Replace the SSH key?"), go)
                            }
                        }
                        AccentButton {
                            visible: app.sshPublicKey !== ""
                            text: qsTr("Copy the public key")
                            onClicked: app.copyText(app.sshPublicKey)
                        }
                    }
                }
            }
        }
    }
}
