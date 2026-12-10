# RSH/1 — the RadioSSH session protocol

RSH/1 runs over a reliable, ordered byte stream between two stations: an
AX.25 connected-mode link (Dire Wolf's data link layer, v2.0 or v2.2), or a
TCP connection on HAMNET or a LAN. Reliability, ordering and retransmission
are the link layer's job; RSH/1 adds framing, authentication, compression and
the terminal.

There are two modes:

* **Shell mode** (the default): a shell on the server behind a pseudo
  terminal, in **clear text**. Authentication proves identities without
  hiding anything, as amateur radio rules require.
* **SSH mode**: the server relays the byte stream to its SSH daemon; the
  client runs a real SSH session through it. Encrypted, so only for services
  and networks where encryption is allowed.

## Framing

```
+------+---------------------+-------------------+
| type | length (LEB128)     | payload           |
| 1 B  | 1-3 bytes           | length bytes      |
+------+---------------------+-------------------+
```

The length is an unsigned LEB128 varint (7 bits per byte, low bits first,
bit 7 set on every byte but the last), at most 65535. Bit 7 of the type
marks a **compressed payload** (DATA and LINE only, see Compression).

Integers in payloads are big-endian. `blob8` is a length byte followed by
that many bytes, `str8` a `blob8` holding UTF-8; `blob16`/`str16` have a
two-byte length.

## Messages

| Type | Name       | Direction | Payload |
|------|------------|-----------|---------|
| 0x01 | HELLO      | C → S | `"RSH1"`, version u8 (1), mode u8 (0 shell, 1 SSH), flags u8, cols u16, rows u16, term str8, user str8, callsign str8, client nonce blob8 (16), method u8 (1 key, 2 password) |
| 0x02 | CHALLENGE  | S → C | server nonce blob8 (16), methods u8, salt blob8, iterations u32, host key blob8 (32), host signature blob8 (64), server callsign str8, server name str8 |
| 0x03 | AUTH       | C → S | method u8; key: public key blob8 (32), signature blob8 (64); password: proof blob8 (32) |
| 0x04 | AUTH_OK    | S → C | flags u8, banner str16 |
| 0x05 | AUTH_FAIL  | S → C | reason (UTF-8) |
| 0x06 | SSH_READY  | S → C | — |
| 0x10 | DATA       | both  | terminal bytes (shell mode) or SSH stream (SSH mode) |
| 0x11 | RESIZE     | C → S | cols u16, rows u16 |
| 0x12 | LINE       | C → S | one line typed in line mode, without its CR |
| 0x13 | LINE_MODE  | C → S | u8, 1 = line mode on |
| 0x14 | EXIT       | S → C | exit code u32 |
| 0x15 | ERROR      | both  | reason (UTF-8); the link is closed after it |
| 0x16 | BYE        | C → S | — |

HELLO flags: `0x01` compression wanted, `0x02` start in line mode.
AUTH_OK flags: `0x01` compression on, `0x02` the server removes the echo of
LINE. CHALLENGE methods: `0x01` key, `0x02` password.

## Shell mode

```
client                                          server
  |--- HELLO (user, callsign, nonce Nc) ---------->|
  |<-- CHALLENGE (Ns, salt, host key, host sig) ---|   server proves its host key
  |    client checks the host key (known_servers)  |
  |--- AUTH (signature | password proof) --------->|
  |<-- AUTH_OK (banner) or AUTH_FAIL --------------|
  |=== DATA / LINE / RESIZE / LINE_MODE ==========>|
  |<========================================= DATA |
  |<------------------------------------ EXIT -----|   the shell ended
```

### Identities

* The **client callsign** is stated in HELLO. On AX.25 it must equal the
  source callsign of the link (the server refuses otherwise); over TCP it is
  the client's word, and only the account check that follows backs it.
* The **server callsign** is given in CHALLENGE. On AX.25 the client checks
  that it is the station it called.
* Callsigns are compared upper case, without `-0`.

### Host key

The server has an Ed25519 key pair (`server_host_key`). In CHALLENGE it signs

```
"RSH1-HOST" || f(client call) || f(server call) || f(Nc) || f(Ns) || f(host key)
```

where `f(x)` is a two-byte big-endian length followed by `x`. The client
verifies the signature, then looks the key up in `known_servers` under the
server callsign (AX.25) or `host:port` (TCP): unknown, the operator compares
the fingerprint (`SHA256:` + base64 of SHA-256 of the key, as OpenSSH prints
them) and accepts it; different, the login stops before anything is sent.

### Client authentication

Both methods sign or prove the same message:

```
"RSH1-AUTH" || method byte || f(client call) || f(server call) || f(user)
            || f(Nc) || f(Ns) || f(host key)
```

* **Key**: the client sends its Ed25519 public key and the signature of the
  message (RFC 8032, Monocypher). The account must list the key.
* **Password**: SCRAM (RFC 5802) over SHA-256. The server stores, per
  account, `salt`, `iterations`, `StoredKey = SHA256(ClientKey)` and
  `ServerKey`, with
  `SaltedPassword = PBKDF2-HMAC-SHA256(password, salt, iterations)` and
  `ClientKey = HMAC(SaltedPassword, "Client Key")`.
  The client sends `proof = ClientKey XOR HMAC(StoredKey, message)`; the
  server recovers `ClientKey` and compares its hash to `StoredKey`. The
  password never crosses the link, and a proof is valid for one pair of
  nonces only.

For an unknown user the server answers with a salt derived from its host key
and the name, so a caller cannot tell existing accounts from others. The
account must also list the client callsign (patterns `CALL`, `CALL-*`, `*`).
Five failures in fifteen minutes from one base callsign lock it out for the
rest of that period.

### The terminal

* **Full mode**: DATA from the client is what the keys produce (xterm
  sequences), gathered for a configurable delay (300 ms by default) so that a
  burst of typing leaves in one transmission.
* **Line mode**: the client sends whole lines (LINE). The server writes the
  line and CR to the shell and, as long as the output matches, removes the
  echo the terminal driver sends back — the client already shows the line.
  Escape sequences mixed into the echo (bracketed paste, cursor moves) pass
  through; at the first other difference (a password prompt that does not
  echo, a line editor that redraws) the server stops removing and lets
  everything through.
* The server gathers the shell's output for a configurable delay (300 ms)
  or 2 KiB before sending it, and stops reading the shell while more than
  4 KiB wait for the link.
* RESIZE changes the size of the pseudo terminal (TIOCSWINSZ, or
  ResizePseudoConsole on Windows).

### Compression

When both sides agree (HELLO flag, server setting), DATA and LINE payloads of
20 bytes or more go through one raw deflate stream per direction (window
32 KiB, level 6), flushed after each message (`Z_SYNC_FLUSH`), and the type
carries bit 7. Shorter payloads are sent as they are and do not enter the
stream, so both histories stay identical. Deflate is a public encoding, not
an encryption.

## SSH mode

```
client                                     server
  |--- HELLO (mode SSH, callsign) ----------->|
  |                                           |--- TCP connect sshd (127.0.0.1:22)
  |<-- SSH_READY -----------------------------|
  |=== DATA (SSH byte stream) ===============>|=== sshd
  |<========================================= |
  |<-- EXIT ----------------------------------|  sshd closed
```

The server must have the relay switched on and the client callsign in its
relay list. The client opens a loopback socket, hands it to libssh, and
bridges it to DATA. libssh is asked for compact algorithms (curve25519,
Ed25519 host keys, chacha20-poly1305) and for compression after
authentication. Host keys are checked against the client's own
`ssh_known_hosts`, under the server's callsign or host name.

## A station that is not a RadioSSH client

An operator connecting with an ordinary packet terminal sends text, not
HELLO: the server answers with a short notice in plain text and disconnects.
The same happens when nothing arrives within 60 seconds.

## Security notes

* Nothing in shell mode is confidential: commands and their output, file
  contents, passwords typed at a `sudo` prompt all cross the air in clear.
  The client warns when it sees a password prompt.
* What is protected: who may log in (signatures, password proofs bound to
  fresh nonces, no replay), and which server answers (host key, trust on
  first use).
* A server run as root never gives a root shell by default: every account
  must name the system user its shell runs as.
