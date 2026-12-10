// ConnectionsPage.qml - the saved destinations: a server's callsign (or a
// host on HAMNET), the account and how to log in.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            SectionTitle { text: qsTr("Connections") }
            AccentButton {
                text: qsTr("New")
                onClicked: profileDialog.edit(app.newProfile(), true)
            }
        }

        Label {
            visible: app.profiles.length === 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: window.theme.muted
            text: qsTr("A connection is a server to call: its callsign and, if needed, the digipeaters on the way "
                       + "(or a host and port on HAMNET), the account to use there, and the mode: a clear-text shell "
                       + "for amateur bands, or real SSH where encryption is allowed.")
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            model: app.profiles
            ScrollBar.vertical: ScrollBar {}
            delegate: Card {
                width: ListView.view.width
                GridLayout {
                    width: parent.width
                    columns: page.width > 600 ? 2 : 1
                    columnSpacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label { text: modelData.name; font.bold: true; font.pixelSize: 16; elide: Text.ElideRight; Layout.fillWidth: true }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.family: app.monoFamily
                            color: window.theme.ink
                            text: modelData.transport === "tcp"
                                  ? "TCP " + modelData.host + ":" + modelData.port
                                  : modelData.server + (modelData.path !== "" ? qsTr(" via %1").arg(modelData.path) : "")
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: window.theme.muted
                            font.pixelSize: 12
                            text: modelData.mode === "ssh"
                                  ? qsTr("SSH (encrypted) as %1, %2").arg(modelData.ssh_user)
                                        .arg(modelData.ssh_auth === "key" ? qsTr("key") : qsTr("password"))
                                  : qsTr("Clear shell as %1, %2%3").arg(modelData.user)
                                        .arg(modelData.auth === "key" ? qsTr("station key") : qsTr("password"))
                                        .arg(modelData.compression ? qsTr(", compressed") : "")
                        }
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
                        spacing: 6
                        Button {
                            text: qsTr("Delete")
                            flat: true
                            onClicked: window.confirm(qsTr("Delete"), qsTr("Delete the connection \"%1\"?").arg(modelData.name),
                                                      function() { app.deleteProfile(modelData.id) })
                        }
                        Button {
                            text: qsTr("Edit")
                            onClicked: profileDialog.edit(app.profile(modelData.id), false)
                        }
                        AccentButton {
                            text: qsTr("Connect")
                            enabled: !app.sessionBusy
                            onClicked: window.connectTo(modelData.id)
                        }
                    }
                }
            }
        }
    }
}
