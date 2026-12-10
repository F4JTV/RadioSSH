/*
 * SessionCodec.h - RSH/1 messages over a Transport, with optional deflate.
 *
 * Both directions keep one raw deflate stream (miniz) for the whole session,
 * flushed after every message: terminal output repeats itself (prompts,
 * paths, column headers), and a dictionary that spans messages compresses
 * a typical listing to a third of its size.  Payloads shorter than
 * CompressMinimum go as they are: for a keystroke the flush marker would
 * cost more than it saves.  Messages that skip the stream are simply not in
 * either side's history, so the two stay in step.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "RshProtocol.h"

#include <QObject>
#include <QPointer>
#include <memory>

class Transport;

class Deflater
{
public:
    Deflater();
    ~Deflater();
    QByteArray compress(const QByteArray &data, bool *ok);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

class Inflater
{
public:
    Inflater();
    ~Inflater();
    QByteArray decompress(const QByteArray &data, bool *ok);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

class SessionCodec : public QObject
{
    Q_OBJECT

public:
    static constexpr int CompressMinimum = 20;

    explicit SessionCodec(Transport *transport, QObject *parent = nullptr);
    ~SessionCodec() override;

    Transport *transport() const { return m_transport; }

    // Plain message.
    void send(quint8 type, const QByteArray &payload = QByteArray());
    // DATA or LINE: deflated when compression is on and the payload is long
    // enough.
    void sendStream(quint8 type, const QByteArray &payload);

    void setCompression(bool on);
    bool compression() const { return m_compress; }

    // Totals for the status bar: what the shell produced or the user typed
    // (raw) against what went on the air (wire).
    quint64 rawOut() const { return m_rawOut; }
    quint64 wireOut() const { return m_wireOut; }
    quint64 rawIn() const { return m_rawIn; }
    quint64 wireIn() const { return m_wireIn; }

    // Bytes received before the first complete message, for telling a
    // stray connection (an ordinary packet terminal) from a client.
    QByteArray unparsed() const { return m_deframer.buffered(); }

signals:
    void message(quint8 type, const QByteArray &payload);
    void protocolError(const QString &reason);
    void statsChanged();

private:
    void onReceived(const QByteArray &data);

    QPointer<Transport> m_transport;
    rsh::Deframer m_deframer;
    std::unique_ptr<Deflater> m_deflater;
    std::unique_ptr<Inflater> m_inflater;
    bool m_compress = false;
    bool m_failed = false;
    quint64 m_rawOut = 0, m_wireOut = 0, m_rawIn = 0, m_wireIn = 0;
};
