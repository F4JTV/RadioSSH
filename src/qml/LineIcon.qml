// LineIcon.qml - small line icons drawn with rectangles: "menu" (three
// bars), "close" (a cross) and "chevron" (a prompt mark).  Symbol
// characters such as U+2630 are missing from Android's fonts and show as
// a crossed box, so icons are drawn rather than typed.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick

Item {
    id: icon
    property string kind: "menu"
    property color color: window.theme.ink
    property real stroke: 2
    implicitWidth: 18
    implicitHeight: 18

    // menu: three bars
    Column {
        visible: icon.kind === "menu"
        anchors.centerIn: parent
        spacing: 4
        Repeater {
            model: 3
            Rectangle { width: icon.width; height: icon.stroke; radius: icon.stroke / 2; color: icon.color }
        }
    }

    // close: two crossed bars
    Repeater {
        model: icon.kind === "close" ? [45, -45] : []
        Rectangle {
            anchors.centerIn: parent
            width: icon.width * 0.95; height: icon.stroke; radius: icon.stroke / 2
            color: icon.color
            rotation: modelData
            antialiasing: true
        }
    }

    // chevron: two bars meeting on the right
    Repeater {
        model: icon.kind === "chevron" ? [45, -45] : []
        Rectangle {
            readonly property real arm: icon.height * 0.4
            width: arm * Math.SQRT2 + icon.stroke / 2; height: icon.stroke; radius: icon.stroke / 2
            x: icon.width * 0.3 + arm / 2 - width / 2
            y: icon.height / 2 + (modelData > 0 ? -arm / 2 : arm / 2) - height / 2
            color: icon.color
            rotation: modelData
            antialiasing: true
        }
    }
}
