// KeyBar.qml - the keys a phone keyboard lacks, and a few a terminal needs
// at hand: Esc, Tab, a sticky Ctrl, the arrows, Ctrl-C and friends.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: bar
    property var view                       // the TerminalView
    property bool ctrl: false
    implicitHeight: flow.implicitHeight + 8
    color: window.theme.panel

    readonly property var keys: [
        { "label": "Esc", "name": "esc" }, { "label": "Tab", "name": "tab" },
        { "label": "Ctrl", "name": "ctrl" },
        { "label": "↑", "name": "up" }, { "label": "↓", "name": "down" },
        { "label": "←", "name": "left" }, { "label": "→", "name": "right" },
        { "label": "^C", "name": "ctrl-c" }, { "label": "^D", "name": "ctrl-d" }, { "label": "^Z", "name": "ctrl-z" },
        { "label": "|", "name": "|" }, { "label": "/", "name": "/" }, { "label": "-", "name": "-" },
        { "label": "~", "name": "~" }, { "label": "PgUp", "name": "pgup" }, { "label": "PgDn", "name": "pgdn" }
    ]

    Flow {
        id: flow
        anchors.fill: parent
        anchors.margins: 4
        spacing: 4
        Repeater {
            model: bar.keys
            delegate: Button {
                text: modelData.label
                font.family: app.monoFamily
                font.pixelSize: 13
                implicitWidth: Math.max(40, contentItem.implicitWidth + 16)
                implicitHeight: 34
                padding: 4
                topInset: 0
                bottomInset: 0
                focusPolicy: Qt.NoFocus
                checkable: modelData.name === "ctrl"
                checked: modelData.name === "ctrl" && bar.ctrl
                onClicked: {
                    if (modelData.name === "ctrl") bar.ctrl = !bar.ctrl
                    else bar.ctrl = false
                    if (bar.view) bar.view.sendSpecial(modelData.name, false)
                }
            }
        }
    }
}
