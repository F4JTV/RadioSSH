/*
 * RshProtocol.h - the RadioSSH session protocol, RSH/1.
 *
 * Messages over a reliable byte stream (an AX.25 connected-mode link, TCP):
 *
 *     type (1 byte) | length (LEB128 varint) | payload (length bytes)
 *
 * Bit 7 of the type marks a payload passed through the session's deflate
 * stream (DATA and LINE only, see SessionCodec).  A session:
 *
 *   client                                 server
 *   HELLO  magic, version, mode, user,
 *          terminal size, client nonce  ->
 *                                       <- CHALLENGE  server nonce, salt,
 *                                                     host key + signature
 *   AUTH   public key + signature, or
 *          password proof               ->
 *                                       <- AUTH_OK (banner) | AUTH_FAIL
 *   DATA / LINE / RESIZE / LINE_MODE   <->  DATA ... EXIT
 *
 * In SSH mode the server answers HELLO with SSH_READY once it has reached
 * the local sshd, and DATA then carries the SSH byte stream untouched.
 *
 * Nothing in the shell mode is encrypted: the authentication is by
 * signature and challenge-response, the content is plain (optionally
 * deflated) text, as amateur radio rules require.  See docs/PROTOCOL.md.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace rsh {

inline const QByteArray &magic()
{
    static const QByteArray m("RSH1");
    return m;
}
constexpr quint8 ProtocolVersion = 1;
constexpr int NonceSize = 16;
constexpr int MaxPayload = 65535;

enum class Mode : quint8 { Shell = 0, Ssh = 1 };

enum class AuthMethod : quint8 { None = 0, Key = 1, Password = 2 };

// Bit flags of CHALLENGE.methods
constexpr quint8 MethodKey = 0x01;
constexpr quint8 MethodPassword = 0x02;

enum Type : quint8 {
    Hello = 0x01,
    Challenge = 0x02,
    Auth = 0x03,
    AuthOk = 0x04,
    AuthFail = 0x05,
    SshReady = 0x06,
    Data = 0x10,
    Resize = 0x11,
    Line = 0x12,
    LineMode = 0x13,
    Exit = 0x14,
    Error = 0x15,
    Bye = 0x16,
};
constexpr quint8 CompressedFlag = 0x80;

// HELLO.flags
constexpr quint8 HelloCompress = 0x01;   // client asks for deflate
constexpr quint8 HelloLineMode = 0x02;   // client starts in line mode
// AUTH_OK.flags
constexpr quint8 OkCompress = 0x01;      // deflate is on in both directions
constexpr quint8 OkEchoSuppress = 0x02;  // the server removes the echo of LINE

// ---- Payload fields -----------------------------------------------------------

class Writer
{
public:
    Writer &u8(quint8 v);
    Writer &u16(quint16 v);
    Writer &u32(quint32 v);
    Writer &raw(const QByteArray &b);            // fixed size, the reader knows it
    Writer &blob8(const QByteArray &b);          // length byte + bytes (<= 255)
    Writer &blob16(const QByteArray &b);         // 2 length bytes + bytes
    Writer &str8(const QString &s) { return blob8(s.toUtf8().left(255)); }
    Writer &str16(const QString &s) { return blob16(s.toUtf8().left(65535)); }
    const QByteArray &bytes() const { return m_buf; }

private:
    QByteArray m_buf;
};

class Reader
{
public:
    explicit Reader(const QByteArray &data) : m_d(data) {}
    quint8 u8();
    quint16 u16();
    quint32 u32();
    QByteArray raw(int n);
    QByteArray blob8();
    QByteArray blob16();
    QString str8() { return QString::fromUtf8(blob8()); }
    QString str16() { return QString::fromUtf8(blob16()); }
    bool ok() const { return m_ok; }
    bool atEnd() const { return m_pos >= m_d.size(); }

private:
    bool need(int n);
    const QByteArray &m_d;
    int m_pos = 0;
    bool m_ok = true;
};

// ---- Framing --------------------------------------------------------------------

QByteArray frame(quint8 type, const QByteArray &payload);

class Deframer
{
public:
    void feed(const QByteArray &data) { m_buf.append(data); }
    // Next complete message; false when none (yet) or after an error.
    bool next(quint8 *type, QByteArray *payload);
    bool failed() const { return m_failed; }
    // Bytes received and not yet consumed (to tell a stray connection).
    const QByteArray &buffered() const { return m_buf; }

private:
    QByteArray m_buf;
    bool m_failed = false;
};

// ---- Messages ----------------------------------------------------------------------

struct HelloMsg
{
    quint8 version = ProtocolVersion;
    Mode mode = Mode::Shell;
    quint8 flags = 0;
    quint16 cols = 80;
    quint16 rows = 24;
    QString term = QStringLiteral("xterm-256color");
    QString user;
    QString callsign;          // the client station; must match the AX.25 source
    QByteArray clientNonce;
    AuthMethod method = AuthMethod::Key;
};
QByteArray encode(const HelloMsg &m);
bool decode(const QByteArray &payload, HelloMsg *m);

struct ChallengeMsg
{
    QByteArray serverNonce;
    quint8 methods = MethodKey | MethodPassword;
    QByteArray salt;           // password method
    quint32 iterations = 0;
    QByteArray hostKey;        // Ed25519 public key of the server, 32 bytes
    QByteArray hostSignature;  // over crypto::hostMessage(), 64 bytes
    QString serverCall;        // the server station, as signed
    QString serverName;        // free text, e.g. "RadioSSH 1.0"
};
QByteArray encode(const ChallengeMsg &m);
bool decode(const QByteArray &payload, ChallengeMsg *m);

struct AuthMsg
{
    AuthMethod method = AuthMethod::Key;
    QByteArray publicKey;      // key method: 32 bytes
    QByteArray signature;      // key method: 64 bytes over crypto::authMessage()
    QByteArray proof;          // password method: 32 bytes
};
QByteArray encode(const AuthMsg &m);
bool decode(const QByteArray &payload, AuthMsg *m);

struct AuthOkMsg
{
    quint8 flags = 0;
    QString banner;
};
QByteArray encode(const AuthOkMsg &m);
bool decode(const QByteArray &payload, AuthOkMsg *m);

QByteArray encodeSize(quint16 cols, quint16 rows);
bool decodeSize(const QByteArray &payload, quint16 *cols, quint16 *rows);

QByteArray encodeExit(qint32 code);
qint32 decodeExit(const QByteArray &payload);

// The text a station that is not a RadioSSH client sees when it connects
// with an ordinary packet terminal.
QByteArray strayBanner(const QString &serverCall);

} // namespace rsh
