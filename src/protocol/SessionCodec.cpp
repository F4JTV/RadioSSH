/*
 * SessionCodec.cpp - RSH/1 messages over a Transport, with optional deflate.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "SessionCodec.h"
#include "Transport.h"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz.h"

#include <cstring>

namespace {
// Raw deflate (no zlib header), 32 KiB window, level 6.
constexpr int WindowBits = -15;
constexpr int Level = 6;
constexpr int MaxInflated = 1 << 20;   // refuse a message that inflates past 1 MiB
} // namespace

struct Deflater::Impl
{
    mz_stream s;
    bool ready = false;
};

Deflater::Deflater() : d(new Impl)
{
    std::memset(&d->s, 0, sizeof(d->s));
    d->ready = mz_deflateInit2(&d->s, Level, MZ_DEFLATED, WindowBits, 8, MZ_DEFAULT_STRATEGY) == MZ_OK;
}

Deflater::~Deflater()
{
    if (d->ready) mz_deflateEnd(&d->s);
}

QByteArray Deflater::compress(const QByteArray &data, bool *ok)
{
    *ok = false;
    if (!d->ready) return QByteArray();
    QByteArray out;
    d->s.next_in = reinterpret_cast<const unsigned char *>(data.constData());
    d->s.avail_in = static_cast<unsigned int>(data.size());
    unsigned char buf[4096];
    for (;;) {
        d->s.next_out = buf;
        d->s.avail_out = sizeof(buf);
        const int rc = mz_deflate(&d->s, MZ_SYNC_FLUSH);
        if (rc != MZ_OK && rc != MZ_BUF_ERROR) return QByteArray();
        out.append(reinterpret_cast<const char *>(buf), int(sizeof(buf) - d->s.avail_out));
        // Done when the input is consumed and the flush did not fill the buffer.
        if (d->s.avail_in == 0 && d->s.avail_out != 0) break;
    }
    *ok = true;
    return out;
}

struct Inflater::Impl
{
    mz_stream s;
    bool ready = false;
};

Inflater::Inflater() : d(new Impl)
{
    std::memset(&d->s, 0, sizeof(d->s));
    d->ready = mz_inflateInit2(&d->s, WindowBits) == MZ_OK;
}

Inflater::~Inflater()
{
    if (d->ready) mz_inflateEnd(&d->s);
}

QByteArray Inflater::decompress(const QByteArray &data, bool *ok)
{
    *ok = false;
    if (!d->ready) return QByteArray();
    QByteArray out;
    d->s.next_in = reinterpret_cast<const unsigned char *>(data.constData());
    d->s.avail_in = static_cast<unsigned int>(data.size());
    unsigned char buf[8192];
    for (;;) {
        d->s.next_out = buf;
        d->s.avail_out = sizeof(buf);
        const int rc = mz_inflate(&d->s, MZ_SYNC_FLUSH);
        if (rc != MZ_OK && rc != MZ_BUF_ERROR && rc != MZ_STREAM_END) return QByteArray();
        out.append(reinterpret_cast<const char *>(buf), int(sizeof(buf) - d->s.avail_out));
        if (out.size() > MaxInflated) return QByteArray();
        if (d->s.avail_in == 0 && d->s.avail_out != 0) break;
        if (rc == MZ_BUF_ERROR && d->s.avail_out != 0) break;
    }
    *ok = true;
    return out;
}


SessionCodec::SessionCodec(Transport *transport, QObject *parent)
    : QObject(parent), m_transport(transport)
{
    connect(transport, &Transport::received, this, &SessionCodec::onReceived);
}

SessionCodec::~SessionCodec() = default;

void SessionCodec::setCompression(bool on)
{
    m_compress = on;
    if (on) {
        if (!m_deflater) m_deflater = std::make_unique<Deflater>();
        if (!m_inflater) m_inflater = std::make_unique<Inflater>();
    }
}

void SessionCodec::send(quint8 type, const QByteArray &payload)
{
    if (!m_transport) return;
    const QByteArray f = rsh::frame(type, payload);
    m_wireOut += quint64(f.size());
    m_rawOut += quint64(f.size());
    m_transport->send(f);
    emit statsChanged();
}

void SessionCodec::sendStream(quint8 type, const QByteArray &payload)
{
    if (!m_transport || payload.isEmpty()) return;
    constexpr int Chunk = 16384;
    if (payload.size() > Chunk) {
        for (int pos = 0; pos < payload.size(); pos += Chunk) sendStream(type, payload.mid(pos, Chunk));
        return;
    }
    QByteArray body = payload;
    quint8 t = type;
    if (m_compress && payload.size() >= CompressMinimum) {
        bool ok = false;
        const QByteArray z = m_deflater->compress(payload, &ok);
        if (ok) {
            body = z;
            t = quint8(type | rsh::CompressedFlag);
        }
    }
    // 16 KiB of input never deflates past the 64 KiB a message may carry.
    const QByteArray f = rsh::frame(t, body);
    m_wireOut += quint64(f.size());
    m_transport->send(f);
    m_rawOut += quint64(payload.size()) + 2;
    emit statsChanged();
}

void SessionCodec::onReceived(const QByteArray &data)
{
    if (m_failed) return;
    m_wireIn += quint64(data.size());
    m_deframer.feed(data);
    quint8 type = 0;
    QByteArray payload;
    while (m_deframer.next(&type, &payload)) {
        if (type & rsh::CompressedFlag) {
            if (!m_inflater) m_inflater = std::make_unique<Inflater>();
            bool ok = false;
            payload = m_inflater->decompress(payload, &ok);
            if (!ok) {
                m_failed = true;
                emit protocolError(tr("Corrupt compressed data"));
                return;
            }
            type = quint8(type & ~rsh::CompressedFlag);
        }
        m_rawIn += quint64(payload.size()) + 2;
        emit message(type, payload);
        if (!m_transport) return;   // a slot tore the session down
    }
    if (m_deframer.failed()) {
        m_failed = true;
        emit protocolError(tr("Malformed message"));
    }
    emit statsChanged();
}
