// SettingsPage.qml - the station, the modem, the AX.25 link, the terminal
// and the display, in sections down one column.  The page edits a copy of
// the settings; Save hands it back, and the modem restarts when its part
// changed.
//
// This file is part of RadioSSH.
// SPDX-License-Identifier: GPL-2.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: page
    property var cfg: ({})
    property bool dirty: false

    function load() {
        cfg = JSON.parse(JSON.stringify(app.config))
        dirty = false
        form.active = false
        form.active = true
    }
    function changed() { dirty = true; status.text = "" }
    function save() {
        var why = app.saveConfig(cfg)
        if (why !== "") { window.inform(qsTr("Settings"), why); return }
        dirty = false
        status.text = qsTr("Saved")
    }
    Component.onCompleted: load()
    Connections {
        target: app
        function onConfigChanged() { if (!page.dirty) page.load() }
    }

    FileDialog {
        id: confFile
        title: qsTr("direwolf.conf")
        onAccepted: { page.cfg.modem.config_file = app.urlToPath(selectedFile.toString()); page.changed(); form.active = false; form.active = true }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: form.height + 24
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            Loader {
                id: form
                x: 12
                y: 12
                width: Math.min(flick.width - 24, 760)
                sourceComponent: formComponent
            }
        }

        Rectangle { Layout.fillWidth: true; height: 1; color: window.theme.line }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            Label { id: status; color: window.theme.ok; Layout.fillWidth: true }
            Button { text: qsTr("Revert"); enabled: page.dirty; onClicked: page.load() }
            AccentButton { text: qsTr("Save"); enabled: page.dirty; onClicked: page.save() }
        }
    }

    Component {
        id: formComponent
        ColumnLayout {
            spacing: 10
            property string pttMode: page.cfg.modem.ptt
            property bool ownFile: page.cfg.modem.own_file

            // ---- station ---------------------------------------------------------------
            SectionTitle { text: qsTr("Station") }
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    Field {
                        label: qsTr("Your callsign")
                        UpperField {
                            text: page.cfg.station.callsign
                            onTextEdited: { page.cfg.station.callsign = text; page.changed() }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: window.theme.muted
                        text: qsTr("The source of every frame, and what servers check against their accounts. "
                                   + "The server of this station listens on its own callsign (Server page).")
                    }
                }
            }

            // ---- modem -----------------------------------------------------------------------
            SectionTitle { text: qsTr("Modem") }
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    RowLayout {
                        Layout.fillWidth: true
                        Led {
                            text: app.modemState === "running" ? app.modemDescription : qsTr("modem %1").arg(app.modemState)
                            level: app.modemState === "running" ? "on" : app.modemState === "stopped" ? "off" : "warn"
                            Layout.fillWidth: true
                        }
                        Button {
                            text: app.modemState === "running" ? qsTr("Stop") : qsTr("Start")
                            enabled: app.modemState === "running" || app.modemState === "stopped"
                            onClicked: app.modemState === "running" ? app.stopModem() : app.startModem()
                        }
                    }
                    WrapSwitch {
                        text: qsTr("Start the modem with the application")
                        checked: page.cfg.modem.auto_start
                        onToggled: { page.cfg.modem.auto_start = checked; page.changed() }
                    }
                    Flow {
                        visible: !window.android
                        Layout.fillWidth: true
                        RadioButton {
                            text: qsTr("Settings below")
                            checked: !page.cfg.modem.own_file
                            onToggled: if (checked) { page.cfg.modem.own_file = false; ownFile = false; page.changed() }
                        }
                        RadioButton {
                            text: qsTr("My own direwolf.conf")
                            checked: page.cfg.modem.own_file
                            onToggled: if (checked) { page.cfg.modem.own_file = true; ownFile = true; page.changed() }
                        }
                    }
                    Field {
                        visible: ownFile && !window.android
                        label: qsTr("File")
                        RowLayout {
                            width: parent.width
                            TextField {
                                Layout.fillWidth: true
                                text: page.cfg.modem.config_file
                                font.family: app.monoFamily
                                onTextEdited: { page.cfg.modem.config_file = text; page.changed() }
                            }
                            Button { text: qsTr("Browse"); onClicked: confFile.open() }
                        }
                    }
                    Label {
                        visible: ownFile && !window.android
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: window.theme.muted
                        text: qsTr("With your own file, the AX.25 link settings below are not used: put PACLEN, MAXFRAME, "
                                   + "FRACK and RETRY in it.")
                    }

                    ColumnLayout {
                        visible: !ownFile || window.android
                        Layout.fillWidth: true
                        Field {
                            label: qsTr("Sound card in")
                            visible: !window.android
                            ChoiceBox {
                                editable: true
                                entries: app.audioInputs()
                                value: page.cfg.modem.audio_in
                                onPicked: function(v) { page.cfg.modem.audio_in = v; page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("Sound card out")
                            visible: !window.android
                            ChoiceBox {
                                editable: true
                                entries: app.audioOutputs()
                                value: page.cfg.modem.audio_out
                                onPicked: function(v) { page.cfg.modem.audio_out = v; page.changed() }
                            }
                        }
                        Label {
                            visible: window.android
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            color: window.theme.muted
                            text: qsTr("The phone's audio: Android switches to a USB sound card or headset by itself when one is plugged in.")
                        }
                        Field {
                            visible: !window.android
                            label: qsTr("Sample rate")
                            ChoiceBox {
                                entries: [ { "value": 22050, "label": "22050 Hz" }, { "value": 44100, "label": "44100 Hz" },
                                           { "value": 48000, "label": "48000 Hz" } ]
                                value: page.cfg.modem.sample_rate
                                onPicked: function(v) { page.cfg.modem.sample_rate = v; page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("Speed")
                            ChoiceBox {
                                entries: [ { "value": 300, "label": qsTr("300 baud (HF)") },
                                           { "value": 1200, "label": qsTr("1200 baud AFSK (VHF/UHF)") },
                                           { "value": 9600, "label": qsTr("9600 baud G3RUH") } ]
                                value: page.cfg.modem.speed
                                onPicked: function(v) { page.cfg.modem.speed = v; page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("PTT")
                            ChoiceBox {
                                entries: [ { "value": "none", "label": qsTr("None (VOX)") },
                                           { "value": "rts", "label": qsTr("Serial adapter, RTS") },
                                           { "value": "dtr", "label": qsTr("Serial adapter, DTR") },
                                           { "value": "cm108", "label": qsTr("USB sound card GPIO (CM108)") } ]
                                value: page.cfg.modem.ptt
                                onPicked: function(v) { page.cfg.modem.ptt = v; pttMode = v; page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("Serial port")
                            visible: (pttMode === "rts" || pttMode === "dtr") && !window.android
                            ChoiceBox {
                                editable: true
                                entries: app.serialPorts()
                                value: page.cfg.modem.ptt_device
                                onPicked: function(v) { page.cfg.modem.ptt_device = v; page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("GPIO")
                            visible: pttMode === "cm108"
                            SpinBox { from: 1; to: 8; value: page.cfg.modem.gpio; onValueModified: { page.cfg.modem.gpio = value; page.changed() } }
                        }
                        Label {
                            visible: pttMode === "none"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            font.pixelSize: 12
                            color: window.theme.warn
                            text: qsTr("Connected mode needs quick turnarounds: the release delay of a VOX makes the transmitter "
                                       + "talk over the answers. A real PTT line is strongly advised.")
                        }
                        Field {
                            label: qsTr("TXDELAY")
                            SpinBox {
                                from: 0; to: 1000; stepSize: 10; editable: true
                                value: page.cfg.modem.txdelay * 10
                                textFromValue: function(v) { return v + " ms" }
                                valueFromText: function(t) { return parseInt(t) }
                                onValueModified: { page.cfg.modem.txdelay = Math.round(value / 10); page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("TXTAIL")
                            SpinBox {
                                from: 0; to: 500; stepSize: 10; editable: true
                                value: page.cfg.modem.txtail * 10
                                textFromValue: function(v) { return v + " ms" }
                                valueFromText: function(t) { return parseInt(t) }
                                onValueModified: { page.cfg.modem.txtail = Math.round(value / 10); page.changed() }
                            }
                        }
                        Field {
                            label: qsTr("PERSIST")
                            SpinBox { from: 0; to: 255; editable: true; value: page.cfg.modem.persistence; onValueModified: { page.cfg.modem.persistence = value; page.changed() } }
                        }
                        Field {
                            label: qsTr("SLOTTIME")
                            SpinBox {
                                from: 0; to: 1000; stepSize: 10; editable: true
                                value: page.cfg.modem.slottime * 10
                                textFromValue: function(v) { return v + " ms" }
                                valueFromText: function(t) { return parseInt(t) }
                                onValueModified: { page.cfg.modem.slottime = Math.round(value / 10); page.changed() }
                            }
                        }
                        WrapSwitch {
                            text: qsTr("Full duplex (satellite, cross-band)")
                            checked: page.cfg.modem.full_duplex
                            onToggled: { page.cfg.modem.full_duplex = checked; page.changed() }
                        }
                    }
                }
            }

            // ---- link ---------------------------------------------------------------------------
            SectionTitle { text: qsTr("AX.25 link") }
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    Field {
                        label: qsTr("PACLEN (bytes per frame)")
                        SpinBox { from: 32; to: 1024; stepSize: 32; editable: true; value: page.cfg.link.paclen; onValueModified: { page.cfg.link.paclen = value; page.changed() } }
                    }
                    Field {
                        label: qsTr("MAXFRAME (window)")
                        SpinBox { from: 1; to: 7; value: page.cfg.link.maxframe; onValueModified: { page.cfg.link.maxframe = value; page.changed() } }
                    }
                    Field {
                        label: qsTr("EMAXFRAME (v2.2 window)")
                        SpinBox { from: 1; to: 63; editable: true; value: page.cfg.link.emaxframe; onValueModified: { page.cfg.link.emaxframe = value; page.changed() } }
                    }
                    Field {
                        label: qsTr("FRACK")
                        SpinBox {
                            from: 1; to: 15; value: page.cfg.link.frack
                            textFromValue: function(v) { return v + " s" }
                            valueFromText: function(t) { return parseInt(t) }
                            onValueModified: { page.cfg.link.frack = value; page.changed() }
                        }
                    }
                    Field {
                        label: qsTr("RETRY")
                        SpinBox { from: 1; to: 15; value: page.cfg.link.retry; onValueModified: { page.cfg.link.retry = value; page.changed() } }
                    }
                    WrapSwitch {
                        text: qsTr("Try AX.25 v2.2 first (larger window, selective reject)")
                        checked: page.cfg.link.v22
                        onToggled: { page.cfg.link.v22 = checked; page.changed() }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: window.theme.muted
                        text: qsTr("1200 baud: PACLEN 128, MAXFRAME 4. 9600 baud: PACLEN 256, MAXFRAME 7. Through digipeaters, raise FRACK.")
                    }
                }
            }

            // ---- terminal --------------------------------------------------------------------
            SectionTitle { text: qsTr("Terminal") }
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    Field {
                        label: qsTr("Font size")
                        SpinBox { from: 7; to: 40; value: page.cfg.terminal.font_size; onValueModified: { page.cfg.terminal.font_size = value; page.changed() } }
                    }
                    Field {
                        label: qsTr("Scrollback (lines)")
                        SpinBox { from: 100; to: 50000; stepSize: 500; editable: true; value: page.cfg.terminal.scrollback; onValueModified: { page.cfg.terminal.scrollback = value; page.changed() } }
                    }
                    Field {
                        label: qsTr("Keys gathered (full mode)")
                        SpinBox {
                            from: 0; to: 3000; stepSize: 50; editable: true
                            value: page.cfg.terminal.key_batch_ms
                            textFromValue: function(v) { return v + " ms" }
                            valueFromText: function(t) { return parseInt(t) }
                            onValueModified: { page.cfg.terminal.key_batch_ms = value; page.changed() }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: window.theme.muted
                        text: qsTr("In full mode, what is typed within this delay leaves in one frame: every transmission costs a TXDELAY.")
                    }
                    WrapSwitch {
                        text: qsTr("Bell")
                        checked: page.cfg.terminal.bell
                        onToggled: { page.cfg.terminal.bell = checked; page.changed() }
                    }
                }
            }

            // ---- interface -------------------------------------------------------------------
            SectionTitle { text: qsTr("Display") }
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    Field {
                        label: qsTr("Theme")
                        ChoiceBox {
                            entries: [ { "value": "dark", "label": qsTr("Dark") }, { "value": "light", "label": qsTr("Light") },
                                       { "value": "red", "label": qsTr("Red (night)") }, { "value": "amber", "label": qsTr("Amber") } ]
                            value: page.cfg.ui.theme
                            onPicked: function(v) { page.cfg.ui.theme = v; page.changed() }
                        }
                    }
                    WrapSwitch {
                        visible: window.android
                        text: qsTr("Keep the screen on")
                        checked: page.cfg.ui.keep_screen_on
                        onToggled: { page.cfg.ui.keep_screen_on = checked; page.changed() }
                    }
                    WrapSwitch {
                        visible: window.android
                        text: qsTr("Keep the session open with the screen off")
                        checked: page.cfg.ui.keep_running
                        onToggled: { page.cfg.ui.keep_running = checked; page.changed() }
                    }
                }
            }

            // ---- about --------------------------------------------------------------------------
            SectionTitle { text: qsTr("About") }
            Card {
                Layout.fillWidth: true
                ColumnLayout {
                    anchors.fill: parent
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("RadioSSH %1 - Dire Wolf %2 - %3").arg(app.version).arg(app.direwolfVersion)
                              .arg(app.sshAvailable ? "libssh " + app.sshVersion : qsTr("no SSH support"))
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WrapAnywhere
                        font.family: app.monoFamily
                        font.pixelSize: 12
                        color: window.theme.muted
                        text: qsTr("Settings folder: %1").arg(app.configFolder)
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: window.theme.muted
                        text: qsTr("GPL-2.0-or-later. Dire Wolf by WB2OSZ (GPL), Monocypher (BSD/CC0), miniz (MIT), libssh (LGPL), mbedTLS (Apache 2.0).")
                    }
                }
            }
        }
    }
}
