/*
 * RshProtocol.cpp - the RadioSSH session protocol, RSH/1.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "RshProtocol.h"

namespace rsh {

// ---- Writer / Reader ---------------------------------------------------------------

Writer &Writer::u8(quint8 v)
{
    m_buf.append(char(v));
    return *this;
}

Writer &Writer::u16(quint16 v)
{
    m_buf.append(char(v >> 8));
    m_buf.append(char(v & 0xff));
    return *this;
}

Writer &Writer::u32(quint32 v)
{
    for (int shift = 24; shift >= 0; shift -= 8) m_buf.append(char((v >> shift) & 0xff));
    return *this;
}

Writer &Writer::raw(const QByteArray &b)
{
    m_buf.append(b);
    return *this;
}

Writer &Writer::blob8(const QByteArray &b)
{
    const QByteArray t = b.left(255);
    u8(quint8(t.size()));
    m_buf.append(t);
    return *this;
}

Writer &Writer::blob16(const QByteArray &b)
{
    const QByteArray t = b.left(65535);
    u16(quint16(t.size()));
    m_buf.append(t);
    return *this;
}

bool Reader::need(int n)
{
    if (!m_ok || n < 0 || m_pos + n > m_d.size()) {
        m_ok = false;
        return false;
    }
    return true;
}

quint8 Reader::u8()
{
    if (!need(1)) return 0;
    return quint8(m_d.at(m_pos++));
}

quint16 Reader::u16()
{
    if (!need(2)) return 0;
    const quint16 v = quint16((quint8(m_d.at(m_pos)) << 8) | quint8(m_d.at(m_pos + 1)));
    m_pos += 2;
    return v;
}

quint32 Reader::u32()
{
    if (!need(4)) return 0;
    quint32 v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | quint8(m_d.at(m_pos + i));
    m_pos += 4;
    return v;
}

QByteArray Reader::raw(int n)
{
    if (!need(n)) return QByteArray();
    const QByteArray b = m_d.mid(m_pos, n);
    m_pos += n;
    return b;
}

QByteArray Reader::blob8()
{
    const int n = u8();
    return raw(n);
}

QByteArray Reader::blob16()
{
    const int n = u16();
    return raw(n);
}


// ---- Framing --------------------------------------------------------------------------

QByteArray frame(quint8 type, const QByteArray &payload)
{
    QByteArray out;
    out.reserve(payload.size() + 4);
    out.append(char(type));
    quint32 len = quint32(payload.size());
    do {
        quint8 b = len & 0x7f;
        len >>= 7;
        if (len) b |= 0x80;
        out.append(char(b));
    } while (len);
    out.append(payload);
    return out;
}

bool Deframer::next(quint8 *type, QByteArray *payload)
{
    if (m_failed || m_buf.size() < 2) return false;
    quint32 len = 0;
    int shift = 0;
    int pos = 1;
    for (;;) {
        if (pos >= m_buf.size()) return false;      // length not complete yet
        const quint8 b = quint8(m_buf.at(pos++));
        len |= quint32(b & 0x7f) << shift;
        if (!(b & 0x80)) break;
        shift += 7;
        if (shift > 21) {
            m_failed = true;
            return false;
        }
    }
    if (len > quint32(MaxPayload)) {
        m_failed = true;
        return false;
    }
    if (m_buf.size() < pos + int(len)) return false;
    *type = quint8(m_buf.at(0));
    *payload = m_buf.mid(pos, int(len));
    m_buf.remove(0, pos + int(len));
    return true;
}


// ---- Messages -----------------------------------------------------------------------------

QByteArray encode(const HelloMsg &m)
{
    Writer w;
    w.raw(magic()).u8(m.version).u8(quint8(m.mode)).u8(m.flags).u16(m.cols).u16(m.rows)
        .str8(m.term).str8(m.user).str8(m.callsign).blob8(m.clientNonce).u8(quint8(m.method));
    return w.bytes();
}

bool decode(const QByteArray &payload, HelloMsg *m)
{
    Reader r(payload);
    if (r.raw(4) != magic()) return false;
    m->version = r.u8();
    const quint8 mode = r.u8();
    m->flags = r.u8();
    m->cols = r.u16();
    m->rows = r.u16();
    m->term = r.str8();
    m->user = r.str8();
    m->callsign = r.str8();
    m->clientNonce = r.blob8();
    const quint8 method = r.u8();
    if (!r.ok() || mode > 1 || method > 2) return false;
    m->mode = Mode(mode);
    m->method = AuthMethod(method);
    return true;
}

QByteArray encode(const ChallengeMsg &m)
{
    Writer w;
    w.blob8(m.serverNonce).u8(m.methods).blob8(m.salt).u32(m.iterations)
        .blob8(m.hostKey).blob8(m.hostSignature).str8(m.serverCall).str8(m.serverName);
    return w.bytes();
}

bool decode(const QByteArray &payload, ChallengeMsg *m)
{
    Reader r(payload);
    m->serverNonce = r.blob8();
    m->methods = r.u8();
    m->salt = r.blob8();
    m->iterations = r.u32();
    m->hostKey = r.blob8();
    m->hostSignature = r.blob8();
    m->serverCall = r.str8();
    m->serverName = r.str8();
    return r.ok() && m->serverNonce.size() == NonceSize && m->hostKey.size() == 32
           && m->hostSignature.size() == 64;
}

QByteArray encode(const AuthMsg &m)
{
    Writer w;
    w.u8(quint8(m.method));
    if (m.method == AuthMethod::Key) w.blob8(m.publicKey).blob8(m.signature);
    else if (m.method == AuthMethod::Password) w.blob8(m.proof);
    return w.bytes();
}

bool decode(const QByteArray &payload, AuthMsg *m)
{
    Reader r(payload);
    const quint8 method = r.u8();
    if (method == quint8(AuthMethod::Key)) {
        m->method = AuthMethod::Key;
        m->publicKey = r.blob8();
        m->signature = r.blob8();
        return r.ok() && m->publicKey.size() == 32 && m->signature.size() == 64;
    }
    if (method == quint8(AuthMethod::Password)) {
        m->method = AuthMethod::Password;
        m->proof = r.blob8();
        return r.ok() && m->proof.size() == 32;
    }
    return false;
}

QByteArray encode(const AuthOkMsg &m)
{
    Writer w;
    w.u8(m.flags).str16(m.banner);
    return w.bytes();
}

bool decode(const QByteArray &payload, AuthOkMsg *m)
{
    Reader r(payload);
    m->flags = r.u8();
    m->banner = r.str16();
    return r.ok();
}

QByteArray encodeSize(quint16 cols, quint16 rows)
{
    Writer w;
    w.u16(cols).u16(rows);
    return w.bytes();
}

bool decodeSize(const QByteArray &payload, quint16 *cols, quint16 *rows)
{
    Reader r(payload);
    *cols = r.u16();
    *rows = r.u16();
    return r.ok() && *cols > 0 && *rows > 0;
}

QByteArray encodeExit(qint32 code)
{
    Writer w;
    w.u32(quint32(code));
    return w.bytes();
}

qint32 decodeExit(const QByteArray &payload)
{
    Reader r(payload);
    const quint32 v = r.u32();
    return r.ok() ? qint32(v) : -1;
}

QByteArray strayBanner(const QString &serverCall)
{
    return QStringLiteral("\r%1: RadioSSH server (RSH/1 protocol).\r"
                          "Connect with the RadioSSH client to open a session.\r"
                          "73\r").arg(serverCall).toLatin1();
}

} // namespace rsh
