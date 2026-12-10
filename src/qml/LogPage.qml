// LogPage.qml - what happened: sessions, the server, the links, the modem.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    property string filter: "all"

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            spacing: 8
            ChoiceBox {
                Layout.preferredWidth: 200
                width: 200
                entries: [ { "value": "all", "label": qsTr("Everything") }, { "value": "session", "label": qsTr("Sessions") },
                           { "value": "server", "label": qsTr("Server") }, { "value": "link", "label": qsTr("AX.25 links") },
                           { "value": "modem", "label": qsTr("Modem") } ]
                value: page.filter
                onPicked: function(v) { page.filter = v }
            }
            Item { Layout.fillWidth: true }
            Button { text: qsTr("Copy"); flat: true; onClicked: app.copyText(app.log.text()) }
            Button { text: qsTr("Clear"); flat: true; onClicked: app.log.clear() }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: window.theme.line }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: app.log
            ScrollBar.vertical: ScrollBar {}
            property bool atEnd: true
            onMovementEnded: atEnd = (contentY + height >= contentHeight - 20)
            onCountChanged: if (atEnd) Qt.callLater(positionViewAtEnd)
            delegate: Item {
                width: list.width
                readonly property bool shown: page.filter === "all" || model.source === page.filter
                height: shown ? row.implicitHeight + 2 : 0
                visible: shown
                RowLayout {
                    id: row
                    x: 8
                    width: parent.width - 16
                    spacing: 8
                    Label {
                        text: model.time
                        font.family: app.monoFamily
                        font.pixelSize: 12
                        color: window.theme.muted
                        Layout.alignment: Qt.AlignTop
                    }
                    Label {
                        text: model.source
                        font.family: app.monoFamily
                        font.pixelSize: 12
                        color: window.theme.muted
                        Layout.preferredWidth: 56
                        Layout.alignment: Qt.AlignTop
                    }
                    Label {
                        text: model.text
                        font.family: app.monoFamily
                        font.pixelSize: 12
                        wrapMode: Text.WrapAnywhere
                        color: model.level === "info" ? window.theme.ink : window.levelColour(model.level)
                        Layout.fillWidth: true
                    }
                }
            }
        }
    }
}
