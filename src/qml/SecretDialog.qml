// SecretDialog.qml - the password (or key passphrase) for one connection.
// Kept in memory for the login only, never written anywhere.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    property string kind
    property var callback: null

    function ask(what, name, done) {
        kind = what
        callback = done
        secret.text = ""
        title = name
        open()
        secret.forceActiveFocus()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(window.width - 16, 440)
    modal: true
    background: Rectangle {
        color: window.theme.panel
        radius: 6
        border.color: window.theme.line
    }
    closePolicy: Popup.CloseOnEscape

    contentItem: ColumnLayout {
        spacing: 8
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.kind === "password" ? qsTr("Password of the account. It is not sent: the client proves it knows it.")
                : dialog.kind === "ssh-password" ? qsTr("SSH password. It travels inside the encrypted SSH session.")
                : qsTr("Passphrase of the SSH key (empty if it has none).")
        }
        TextField {
            id: secret
            Layout.fillWidth: true
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            onAccepted: dialog.accept()
        }
    }
    footer: DialogButtonBox {
        Button { text: qsTr("Cancel"); DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
        AccentButton { text: qsTr("Connect"); DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
    onAccepted: {
        var s = secret.text
        secret.text = ""
        if (callback) callback(s)
    }
    onRejected: secret.text = ""
}
