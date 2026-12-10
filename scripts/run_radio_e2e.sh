#!/usr/bin/env bash
#
# End to end through two embedded modems: radiossh-server and a scripted
# client, each in its own process with its own Dire Wolf, joined by audio.
# What one transmits (ALSA "file" plugin into a FIFO) is what the other
# receives (Dire Wolf's "stdin" input).  AFSK 1200 baud, AX.25 connected
# mode, the RSH/1 protocol, a real shell: everything but the radios.
#
#   scripts/run_radio_e2e.sh <build dir>
#
# Linux only (ALSA).  Full duplex on both sides: each direction has its own
# pipe, and a silent pipe gives the receiver no samples to clear its DCD.
#
# This file is part of RadioSSH.
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail

BUILD="$(cd "${1:-build}" && pwd)"
TMP="$(mktemp -d)"
SERVER_PID=""
cleanup() {
    [ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2>/dev/null || true
    wait 2>/dev/null || true
    rm -rf "$TMP"
}
trap cleanup EXIT

mkfifo "$TMP/to_server" "$TMP/to_client"

# ALSA devices that write raw samples into the pipes.
cat > "$TMP/asoundrc" <<EOF
pcm.e2e_to_server { type file; slave.pcm "null"; file "$TMP/to_server"; format "raw"; }
pcm.e2e_to_client { type file; slave.pcm "null"; file "$TMP/to_client"; format "raw"; }
EOF

common="ARATE 44100
ACHANNELS 1
CHANNEL 0
MODEM 1200
TXDELAY 20
TXTAIL 10
PERSIST 255
SLOTTIME 1
FULLDUP ON
PACLEN 128
MAXFRAME 4
FRACK 3
RETRY 10"
printf 'ADEVICE stdin e2e_to_client\nMYCALL F4SRV\n%s\n' "$common" > "$TMP/server.conf"
printf 'ADEVICE stdin e2e_to_server\nMYCALL F4CLI\n%s\n' "$common" > "$TMP/client.conf"

# Separate settings folders for the two programs.
export HOME="$TMP/home"
mkdir -p "$HOME"
cp "$TMP/asoundrc" "$HOME/.asoundrc"
export XDG_CONFIG_HOME="$TMP/server-config" XDG_DATA_HOME="$TMP/server-data"

# The client's key, and an account for it on the server.
"$BUILD/radio_e2e_keygen" "$TMP/client_key" > "$TMP/client_key.pub"
"$BUILD/radiossh-server" --add-user e2e --callsigns 'F4CLI-*' \
    $( [ "$(id -u)" = 0 ] && echo --system-user root ) --shell /bin/sh >/dev/null
"$BUILD/radiossh-server" --add-key e2e $(cat "$TMP/client_key.pub") >/dev/null
printf '{"server":{"enabled":true,"callsign":"F4SRV-10","output_delay_ms":300},"station":{"callsign":"F4SRV"}}' \
    > "$TMP/server.json"

# Read-write opens of the pipes never block, whichever side comes first.
"$BUILD/radiossh-server" --config "$TMP/server.json" --modem-conf "$TMP/server.conf" \
    0<>"$TMP/to_server" > "$TMP/server.log" 2>&1 &
SERVER_PID=$!
sleep 2

export XDG_CONFIG_HOME="$TMP/client-config" XDG_DATA_HOME="$TMP/client-data"
set +e
"$BUILD/radio_e2e_client" "$TMP/client.conf" F4CLI-1 F4SRV-10 "$TMP/client_key" e2e 0<>"$TMP/to_client"
rc=$?
set -e
echo
echo "---- server log"
cat "$TMP/server.log"
exit $rc
