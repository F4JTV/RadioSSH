// ChoiceBox.qml - a combo box over a list of {value, label} entries (or
// plain strings) that edits a value: the entry matching it is shown, a
// choice writes it back.  Editable when the list may not hold every valid
// value (a sound card by name, a serial port).
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls

ComboBox {
    id: box
    property var entries: []
    property var value
    signal picked(var value)

    width: parent ? parent.width : implicitWidth
    model: entries
    textRole: entries.length > 0 && typeof entries[0] === "object" ? "label" : ""

    function valueAt(i) {
        var e = entries[i]
        return typeof e === "object" ? e.value : e
    }
    function sync() {
        for (var i = 0; i < entries.length; ++i) {
            if (String(valueAt(i)) === String(value)) { currentIndex = i; if (editable) editText = displayText; return }
        }
        currentIndex = -1
        if (editable) editText = value === undefined ? "" : String(value)
    }
    onValueChanged: sync()
    onEntriesChanged: sync()
    Component.onCompleted: sync()
    onActivated: function(index) { value = valueAt(index); picked(value) }
    onAccepted: if (editable) { value = editText; picked(value) }
}
