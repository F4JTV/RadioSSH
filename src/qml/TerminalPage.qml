// TerminalPage.qml - the session: the terminal, the line being typed in
// line mode, the keys a phone lacks.  Without a session, the saved
// connections to pick from.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import RadioSSH.Terminal

Item {
    id: page
    property var history: []
    property int historyPos: -1
    property bool hideLine: false
    property int fontSize: app.config.terminal ? app.config.terminal.font_size : 13
    readonly property bool narrow: width < 640

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ---- session bar ----------------------------------------------------------
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: bar.implicitHeight + 8
            color: window.theme.panel
            RowLayout {
                id: bar
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 6
                spacing: 8
                Label {
                    text: app.sessionBusy ? app.sessionTitle : qsTr("Not connected")
                    font.bold: true
                    elide: Text.ElideRight
                    Layout.maximumWidth: page.width * (page.narrow ? 0.45 : 0.35)
                }
                Rectangle {
                    visible: app.sessionBusy
                    radius: 3
                    color: app.sessionSsh ? window.theme.ok : window.theme.warn
                    implicitWidth: modeLabel.implicitWidth + 10
                    implicitHeight: modeLabel.implicitHeight + 4
                    Label {
                        id: modeLabel
                        anchors.centerIn: parent
                        text: app.sessionSsh ? qsTr("SSH") : qsTr("CLEAR")
                        font.pixelSize: 11
                        font.bold: true
                        color: window.theme.onAccent
                    }
                }
                Label {
                    visible: app.sessionBusy && window.wide
                    text: app.statsText
                    font.family: app.monoFamily
                    font.pixelSize: 12
                    color: window.theme.muted
                }
                Label {
                    visible: !window.wide && app.sessionBusy && !app.sessionActive
                    text: app.statusText
                    elide: Text.ElideRight
                    color: window.theme.muted
                    Layout.fillWidth: true
                }
                Item { Layout.fillWidth: true; visible: window.wide || app.sessionActive || !app.sessionBusy }
                ToolButton {
                    visible: !page.narrow
                    text: "A−"
                    font.pixelSize: 13
                    onClicked: page.fontSize = Math.max(7, page.fontSize - 1)
                }
                ToolButton {
                    visible: !page.narrow
                    text: "A+"
                    font.pixelSize: 13
                    onClicked: page.fontSize = Math.min(40, page.fontSize + 1)
                }
                Switch {
                    id: lineSwitch
                    text: page.narrow ? "" : qsTr("Line mode")
                    checked: app.lineMode
                    onToggled: app.lineMode = checked
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Line mode: type a whole line, sent on Enter (economical on the air). "
                                       + "Off: every key goes to the shell (for nano, less, htop...).")
                }
                Button {
                    visible: app.sessionBusy
                    text: page.narrow ? "" : app.sessionActive ? qsTr("Disconnect") : qsTr("Cancel")
                    flat: true
                    onClicked: app.sessionActive ? app.disconnectSession() : app.abortSession()
                    LineIcon { visible: page.narrow; anchors.centerIn: parent; kind: "close"; width: 14; height: 14 }
                }
            }
        }

        // ---- clear-mode warning at a password prompt --------------------------------
        Rectangle {
            visible: app.passwordPrompt && !app.sessionSsh
            Layout.fillWidth: true
            implicitHeight: warnLabel.implicitHeight + 10
            color: window.theme.warn
            Label {
                id: warnLabel
                anchors.fill: parent
                anchors.margins: 5
                wrapMode: Text.Wrap
                color: window.theme.onAccent
                text: qsTr("Clear-text session: a password typed now goes on the air unencrypted. "
                           + "It is hidden on screen only.")
            }
        }

        // ---- the terminal ---------------------------------------------------------------
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            TerminalView {
                id: term
                anchors.fill: parent
                terminal: app.terminal
                fontSize: page.fontSize
                foreground: window.theme.termFg
                background: window.theme.termBg
                cursorColor: window.theme.termCursor
                selectionColor: window.theme.termSel
                lightTheme: window.theme.light
                monochrome: window.theme.termMono
                inputEnabled: app.sessionActive && !app.lineMode
                focus: inputEnabled
                onKeyInput: function(data) { app.terminalInput(data) }
                onInputEnabledChanged: if (inputEnabled) forceActiveFocus()
            }

            // Back to the bottom after reading the scrollback.
            RoundButton {
                visible: term.scrollOffset > 0
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 12
                text: "↓"
                onClicked: term.scrollToBottom()
            }

            // Copy and paste, for a mouse or a finger.
            Row {
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 6
                spacing: 4
                visible: term.hasSelection
                Button { text: qsTr("Copy"); onClicked: { term.copySelection(); term.clearSelection() } }
            }

            // ---- no session: the saved connections -----------------------------------
            Card {
                visible: !app.sessionBusy
                anchors.centerIn: parent
                width: Math.min(parent.width - 32, 520)
                ColumnLayout {
                    width: parent.width
                    spacing: 8
                    SectionTitle { text: qsTr("Open a session") }
                    Label {
                        visible: app.profiles.length === 0
                        text: qsTr("No connection saved yet. Add one in Connections: the server's callsign, "
                                   + "your account there, and how to log in.")
                        wrapMode: Text.Wrap
                        color: window.theme.muted
                        Layout.fillWidth: true
                    }
                    Label {
                        visible: app.modemState !== "running"
                        text: qsTr("The modem is not running: radio connections need it (Start modem, top right).")
                        wrapMode: Text.Wrap
                        color: window.theme.warn
                        Layout.fillWidth: true
                    }
                    Repeater {
                        model: app.profiles
                        delegate: RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Label { text: modelData.name; font.bold: true; elide: Text.ElideRight; Layout.fillWidth: true }
                                Label {
                                    text: (modelData.transport === "tcp" ? modelData.host + ":" + modelData.port
                                                                         : modelData.server + (modelData.path ? " via " + modelData.path : ""))
                                          + " · " + (modelData.mode === "ssh" ? "SSH" : qsTr("clear"))
                                    font.family: app.monoFamily
                                    font.pixelSize: 12
                                    color: window.theme.muted
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }
                            AccentButton {
                                text: qsTr("Connect")
                                onClicked: window.connectTo(modelData.id)
                            }
                        }
                    }
                    Button {
                        text: qsTr("Manage connections")
                        flat: true
                        onClicked: window.show("connections")
                    }
                }
            }
        }

        // ---- keys a phone lacks ---------------------------------------------------------
        KeyBar {
            Layout.fillWidth: true
            view: term
            visible: app.sessionActive && (window.android || !app.lineMode)
        }

        // ---- the line being typed (line mode) --------------------------------------------
        Rectangle {
            visible: app.sessionActive && app.lineMode
            Layout.fillWidth: true
            implicitHeight: lineRow.implicitHeight + 10
            color: window.theme.panel
            RowLayout {
                id: lineRow
                anchors.fill: parent
                anchors.margins: 5
                spacing: 6
                LineIcon {
                    kind: "chevron"
                    color: window.theme.accent
                    width: 12; height: 14
                }
                TextField {
                    id: line
                    Layout.fillWidth: true
                    font.family: app.monoFamily
                    echoMode: page.secret ? TextInput.Password : TextInput.Normal
                    inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase | Qt.ImhPreferLatin
                    focus: app.lineMode
                    onAccepted: page.sendLine()
                    Keys.onUpPressed: page.recall(1)
                    Keys.onDownPressed: page.recall(-1)
                    Keys.onPressed: function(event) {
                        if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_C && line.selectedText === "") {
                            app.sendControl("ctrl-c"); event.accepted = true
                        } else if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_D && line.text === "") {
                            app.sendControl("ctrl-d"); event.accepted = true
                        }
                    }
                }
                ToolButton {
                    text: page.hideLine ? "●●" : "Aa"
                    checkable: true
                    checked: page.hideLine
                    onToggled: page.hideLine = checked
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Hide what is typed (passwords)")
                }
                AccentButton {
                    text: qsTr("Send")
                    onClicked: page.sendLine()
                }
            }
        }
    }

    readonly property bool secret: hideLine || app.passwordPrompt

    function sendLine() {
        var t = line.text
        app.sendLine(t, page.secret)
        if (!page.secret && t !== "" && (history.length === 0 || history[history.length - 1] !== t)) {
            history.push(t)
            if (history.length > 200) history.shift()
        }
        historyPos = -1
        line.text = ""
        hideLine = false
        line.forceActiveFocus()
    }
    function recall(step) {
        if (history.length === 0) return
        if (historyPos < 0) historyPos = history.length
        historyPos = Math.max(0, Math.min(history.length, historyPos - step))
        line.text = historyPos < history.length ? history[historyPos] : ""
    }

    Connections {
        target: app
        function onSessionChanged() {
            if (app.sessionActive && app.lineMode) line.forceActiveFocus()
        }
    }
}
