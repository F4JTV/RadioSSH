/*
 * Transport.h - a reliable, ordered byte stream between two stations.
 *
 * The RadioSSH protocol runs on top of this and does not care what carries
 * the bytes: an AX.25 connected-mode link through the embedded modem
 * (Ax25Transport), a TCP connection over HAMNET or a LAN (TcpTransport), or
 * an in-memory pipe for the tests (LoopbackTransport).
 *
 * send() never blocks and never fails: data is buffered and handed to the
 * carrier as fast as its flow control allows.  pendingBytes() tells how much
 * has not left yet, which the sessions use to stop reading from a shell that
 * produces output faster than the radio can carry it.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class Transport : public QObject
{
    Q_OBJECT

public:
    enum class State { Connecting, Open, Closing, Closed };
    Q_ENUM(State)

    explicit Transport(QObject *parent = nullptr) : QObject(parent) {}
    ~Transport() override = default;

    State state() const { return m_state; }
    bool isOpen() const { return m_state == State::Open; }

    // Queue bytes for the peer.  Ignored unless open.
    virtual void send(const QByteArray &data) = 0;

    // Close gracefully: what is queued is delivered first (within a bound),
    // then the link is taken down.  closed() follows.
    virtual void close() = 0;

    // Close now, dropping what is queued.
    virtual void abort() = 0;

    // Bytes accepted by send() and not yet delivered to the peer (or, for
    // the radio, not yet acknowledged).
    virtual qint64 pendingBytes() const = 0;

    // Who is at the other end: a callsign, or host:port.
    virtual QString peerName() const = 0;
    // Who we are on this transport.
    virtual QString localName() const = 0;
    // "AX.25", "TCP", ...
    virtual QString kind() const = 0;

    quint64 bytesSent() const { return m_bytesSent; }
    quint64 bytesReceived() const { return m_bytesReceived; }

signals:
    void opened();
    void received(const QByteArray &data);
    void closed(const QString &reason);
    // pendingBytes() fell to zero.
    void drained();
    void statsChanged();

protected:
    void setState(State s) { m_state = s; }
    void countSent(qint64 n) { m_bytesSent += quint64(n); emit statsChanged(); }
    void countReceived(qint64 n) { m_bytesReceived += quint64(n); emit statsChanged(); }

private:
    State m_state = State::Connecting;
    quint64 m_bytesSent = 0;
    quint64 m_bytesReceived = 0;
};
