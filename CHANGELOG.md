# Changelog

## 1.0.0 — 2026-12-10

First release.

* Remote shell over AX.25 connected mode, Dire Wolf 1.8 compiled in (the
  embedding of AX25Chess, extended to drive Dire Wolf's data link layer).
* RSH/1 protocol: clear-text shell with Ed25519 or SCRAM-SHA-256 password
  authentication, server host key checked on first use, deflate
  compression, line mode with server-side echo removal, full terminal mode.
* SSH mode: a real SSH session (libssh) carried to the server's sshd.
* TCP transport for HAMNET and LANs.
* xterm-compatible terminal emulator in Qt Quick, with a key bar for phones.
* Server in the application (Linux, Windows: pseudo terminal, ConPTY) and
  headless `radiossh-server` with account management and a systemd unit.
* Packages: Windows installer and portable zip, Debian package (Ubuntu
  24.04, Raspberry Pi OS), AppImage, Android APK.
