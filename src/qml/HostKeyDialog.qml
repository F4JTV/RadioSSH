// HostKeyDialog.qml - a server's key seen for the first time, or a key that
// changed.  Nothing is sent before the operator answers.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    property string identity
    property string fingerprint
    property string keyType
    property bool changed: false
    property bool ssh: false
    property int answer: 0

    function ask(id, fp, type, isChanged, isSsh) {
        identity = id
        fingerprint = fp
        keyType = type
        changed = isChanged
        ssh = isSsh
        answer = 0
        title = changed ? qsTr("THE SERVER KEY HAS CHANGED") : qsTr("New server")
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(window.width - 16, 560)
    modal: true
    background: Rectangle {
        color: window.theme.panel
        radius: 6
        border.color: window.theme.line
    }
    closePolicy: Popup.NoAutoClose

    contentItem: ColumnLayout {
        spacing: 10
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: dialog.changed ? window.theme.alert : window.theme.ink
            text: dialog.changed
                  ? qsTr("%1 answers with a key other than the one recorded. Someone may be posing as this server, "
                         + "or its operator made a new key. Do not go on unless the operator confirms the new fingerprint.")
                        .arg(dialog.identity)
                  : qsTr("First contact with %1. Check this fingerprint with the operator of the server "
                         + "(on the air, by phone) before accepting it.").arg(dialog.identity)
        }
        Label { text: dialog.ssh ? qsTr("SSH host key (%1)").arg(dialog.keyType) : qsTr("RadioSSH host key"); color: window.theme.muted }
        Label {
            Layout.fillWidth: true
            text: dialog.fingerprint
            font.family: app.monoFamily
            font.pixelSize: 15
            font.bold: true
            wrapMode: Text.WrapAnywhere
            color: window.theme.accent
        }
    }

    footer: Flow {
        spacing: 8
        padding: 8
        layoutDirection: Qt.RightToLeft
        AccentButton {
            text: qsTr("Accept and remember")
            enabled: !dialog.changed || confirmChange.checked
            onClicked: { dialog.answer = 2; dialog.close() }
        }
        Button {
            text: qsTr("Accept this time")
            enabled: !dialog.changed || confirmChange.checked
            onClicked: { dialog.answer = 1; dialog.close() }
        }
        Button {
            text: qsTr("Refuse")
            onClicked: { dialog.answer = 0; dialog.close() }
        }
        CheckBox {
            id: confirmChange
            visible: dialog.changed
            text: qsTr("The operator confirmed it")
        }
    }
    onClosed: { app.answerHostKey(answer); confirmChange.checked = false }
}
