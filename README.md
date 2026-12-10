# RadioSSH

A remote shell between amateur radio stations over **AX.25 packet radio**.
The client opens a terminal on a remote station; the server gives one. The
modem is **Dire Wolf**, compiled into the program: a sound card and a PTT
line are all the hardware needed.

One code base in C++ and Qt Quick, for **Windows**, **Linux** (Ubuntu,
Raspberry Pi OS) and **Android** (client).

---

## Two modes

| | Shell mode (default) | SSH mode |
|---|---|---|
| On the air | clear text | encrypted SSH stream |
| Where | amateur frequencies | only where encryption is allowed |
| Login | station key (Ed25519 signature) or password (challenge, never sent) | SSH password or key |
| Server side | a shell behind a pseudo terminal | relay to the local `sshd` |
| Overhead | a few bytes per message, deflate compression | SSH key exchange: tens of seconds at 1200 baud |

**Amateur radio rules forbid encryption.** The shell mode is made for them:
everything is readable on the air, only the identities are proven. The SSH
mode exists for the services and networks where encryption is permitted; it
is off on the server until switched on, and limited to a list of callsigns.

## Features

* **AX.25 connected mode** through Dire Wolf's data link layer (v2.0/v2.2,
  SABM(E), windows, retransmissions, digipeaters), with flow control so a
  chatty program never floods the link.
* **Terminal**: an xterm-compatible emulator (colours, alternate screen,
  line drawing, scrollback), selection and copy/paste.
  * **Line mode**: type a line, it leaves on Enter in one transmission; the
    server removes the echo the shell would send back. Command history.
  * **Full mode**: every key goes to the shell, for `nano`, `less`, `htop`;
    keystrokes are gathered for a few hundred milliseconds per transmission.
  * A key bar for what a phone keyboard lacks (Esc, Tab, Ctrl, arrows, ^C...).
  * A warning when a password prompt appears in clear mode.
* **Authentication** without sending secrets: Ed25519 signatures, SCRAM
  passwords, a server host key checked on first use, per-account callsign
  lists, lockout after repeated failures.
* **Compression**: one deflate stream per direction for the session —
  listings shrink to about a third.
* **Server** in the application (desktop) and **headless**
  (`radiossh-server`, systemd unit) for a Raspberry Pi at a high point:
  accounts, keys, several sessions at once, idle timeout, optional TCP
  listener for HAMNET or a LAN.
* **TCP transport** as well as radio, same protocol: HAMNET links, tests
  without a radio.

The protocol is described in [docs/PROTOCOL.md](docs/PROTOCOL.md).

---

## Getting started

### Client

1. **Settings**: your callsign, the sound card, the PTT (a real PTT line is
   strongly advised for connected mode), the speed. Save: the modem starts.
2. **Keys**: copy this station's public key (`rsh-ed25519 ...`) and give it
   to the operator of each server you will use.
3. **Connections → New**: the server's callsign (and digipeaters if any),
   your account name there, *station key* or *password*.
4. **Connect**. The first time, compare the server's fingerprint with its
   operator, then accept it.

### Server (application)

1. **Server**: check the callsign (default: yours with SSID 10), start it.
2. **Accounts → Add**: a name, the callsigns allowed (`F4ABC-*` for every
   SSID), then a password and/or the client's public key.
3. Give your **host key fingerprint** to your users so they can check it.

On Linux and Windows the shell is the user's login shell (`cmd.exe` on
Windows unless another is set). A server run as **root** requires each
account to name the **system user** its shell runs as.

### Headless server (Raspberry Pi, systemd)

The `.deb` installs `radiossh-server` and a systemd unit (not enabled),
with its settings in `/etc/RadioSSH`:

```sh
sudo XDG_CONFIG_HOME=/etc radiossh-server --init --callsign F4ABC-10
sudo nano /etc/RadioSSH/config.json        # "station", "modem": sound card, PTT
sudo XDG_CONFIG_HOME=/etc radiossh-server --add-user alice --callsigns 'F4XYZ-*' --system-user alice
sudo XDG_CONFIG_HOME=/etc radiossh-server --passwd alice
sudo XDG_CONFIG_HOME=/etc radiossh-server --add-key alice rsh-ed25519 AAAA... F4XYZ@radiossh
sudo XDG_CONFIG_HOME=/etc radiossh-server --show-hostkey
sudo systemctl enable --now radiossh-server
journalctl -u radiossh-server -f
```

`radiossh-server --help` lists every option (`--tcp`, `--modem-conf`,
`--list-users`, ...).

### SSH mode

* Server: **Server → SSH relay**: switch it on, give the `sshd` address
  (127.0.0.1:22) and the callsigns allowed.
* Client: a connection in *Real SSH* mode, with the SSH user and a password
  or a key (Keys → *SSH key* generates an Ed25519 key in OpenSSH format;
  put its public part in `~/.ssh/authorized_keys` on the server).

### Radio settings

| Speed | PACLEN | MAXFRAME | TXDELAY | Notes |
|---|---|---|---|---|
| 1200 baud AFSK | 128 | 4 | 300 ms | the default |
| 9600 baud G3RUH | 256 | 7 | 100-150 ms | radio with a data port |
| 300 baud (HF) | 64 | 2 | 300 ms | line mode only, patience |

Through digipeaters, raise FRACK. Line mode with compression is by far the
most economical way to work.

---

## Building

Everything is built from the project folder. The Dire Wolf sources
(tag 1.8, with the patches in `patches/direwolf`) are fetched by the scripts.

### Linux (Ubuntu 24.04, Debian, Raspberry Pi OS)

```sh
./build_linux.sh --deps --test   # dependencies (sudo), build, unit tests
./build_linux.sh --e2e           # two embedded modems end to end over audio pipes
./make_deb.sh                    # radiossh_<version>_<arch>.deb
./make_appimage.sh               # RadioSSH-<version>-<arch>.AppImage
```

`make_deb.sh` packages for the machine it runs on: run it on a Raspberry Pi
for an `arm64` or `armhf` package. The AppImage starts the application, or
the server with `server` as first argument.

### Windows

In a *x64 Native Tools Command Prompt for VS 2022* (or 2026), with Visual
Studio (*Desktop development with C++* and *C++ Clang Compiler for
Windows*), Qt 6 for MSVC 64-bit, git and Inno Setup 6. Set `QT_DIR` at the
top of the script, then:

```bat
build_all.bat /deps
```

It builds libssh and mbedTLS (first run), RadioSSH, and produces in
`installer\output`:
`RadioSSH-<version>-setup.exe` and `RadioSSH-<version>-portable-win64.zip`.
The portable version keeps its settings in a `settings` folder beside the
program. `/nossh` builds without the SSH mode.

### Android (from Ubuntu 24.04)

```sh
./build_android.sh --setup --install   # first time: JDK, SDK, NDK, Qt, signing key
./build_android.sh --install           # build, sign, install on the phone
```

libssh and mbedTLS are built for the phone's ABI on the first run. The phone
is a client: no server on Android.

### Tests

* `ctest` (unit tests): protocol, signatures (RFC 8032 vectors), password
  proofs, compression, terminal emulator, client and server sessions with a
  real shell over an in-memory link and TCP, the modem's connected mode.
* `scripts/run_radio_e2e.sh build`: two processes, two Dire Wolf modems at
  1200 baud joined by audio pipes, a key login and commands.
* `tst_ssh` with `RADIOSSH_TEST_SSHD=host:port:user:password`: the SSH mode
  against a real `sshd`.

---

## Files

| What | Linux | Windows | Android |
|---|---|---|---|
| Settings, keys, accounts | `~/.config/RadioSSH` | `%LOCALAPPDATA%\RadioSSH` | private storage |
| Headless server (systemd) | `/etc/RadioSSH` | — | — |

* `config.json`: settings and connections (never a password).
* `client_key`: this station's key (keep it private).
* `known_servers`, `ssh_known_hosts`: the servers accepted.
* `accounts.json`, `server_host_key`: the server's accounts and identity.
* `direwolf.conf`: generated from the settings, unless you choose your own.

## Licences

RadioSSH is free software under the GNU GPL, version 2 or later. It contains
Dire Wolf by John Langner, WB2OSZ (GPL-2.0-or-later), Monocypher (BSD-2-Clause
or CC0), miniz (MIT), and uses libssh (LGPL-2.1) with mbedTLS (Apache-2.0)
or OpenSSL, and Qt (LGPL-3.0).

RadioSSH Community
