/*
 * Ax25Link.h - AX.25 connected-mode links through the embedded modem.
 *
 * Ax25LinkManager sits on the DirewolfEngine, places connect requests,
 * registers the callsigns that accept incoming connections, and routes the
 * link events of the core to one Ax25Transport per link.
 *
 * Flow control: the link layer of the core queues whatever it is given, so
 * the transport keeps the queue short itself.  It hands over at most a
 * window of PACLEN-sized chunks (twice MAXFRAME: one transmission's worth
 * on the air and one waiting) and asks the core how many are still
 * unacknowledged before giving more.  What the shell produces meanwhile
 * stays in the transport, where pendingBytes() lets the session pause it.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Transport.h"

#include <QHash>
#include <QList>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <deque>

class DirewolfEngine;
class Ax25LinkManager;

class Ax25Transport : public Transport
{
    Q_OBJECT

public:
    void send(const QByteArray &data) override;
    void close() override;
    void abort() override;
    qint64 pendingBytes() const override;
    QString peerName() const override { return m_remote; }
    QString localName() const override { return m_own; }
    QString kind() const override { return QStringLiteral("AX.25"); }

    int channel() const { return m_chan; }
    QString digipeaters() const { return m_digis; }
    bool incoming() const { return m_incoming; }

private:
    friend class Ax25LinkManager;
    Ax25Transport(Ax25LinkManager *manager, int chan, const QString &own, const QString &remote,
                  const QString &digis, bool incoming);

    void onEstablished();
    void onTerminated(const QString &reason);
    void onData(const QByteArray &data);
    void onOutstanding(int count);
    void schedulePump();
    void pump();
    void query();
    void finishClose();

    Ax25LinkManager *m_manager;
    int m_chan;
    QString m_own;
    QString m_remote;
    QString m_digis;
    bool m_incoming;

    QByteArray m_out;                 // not yet handed to the core
    std::deque<int> m_inFlight;       // sizes of the chunks handed over, oldest first
    qint64 m_inFlightBytes = 0;
    int m_queryBase = -1;             // m_inFlight.size() when the pending query was made
    bool m_pumpScheduled = false;
    QTimer m_poll;                    // asks the core again while chunks are unacknowledged
    QTimer m_closeTimer;              // bounds the wait for the queue to drain on close()
};

class Ax25LinkManager : public QObject
{
    Q_OBJECT

public:
    explicit Ax25LinkManager(DirewolfEngine *engine, QObject *parent = nullptr);
    ~Ax25LinkManager() override;

    DirewolfEngine *engine() const { return m_engine; }

    // Place a call.  The transport reports opened() or closed().
    Ax25Transport *connectTo(int chan, const QString &ownCall, const QString &remoteCall,
                             const QString &digipeaters);

    // Accept incoming connections to ownCall on chan; registered again by
    // itself each time the modem starts.
    void listen(int chan, const QString &ownCall);
    void stopListening(int chan, const QString &ownCall);
    bool isListening(int chan, const QString &ownCall) const;

    QList<Ax25Transport *> transports() const;

    // Chunk size and window used for flow control.
    int paclen() const;
    int window() const;

signals:
    // A station connected to one of our listening callsigns.  The transport
    // is open; the receiver takes ownership (setParent) or it is deleted
    // with the manager.
    void incoming(Ax25Transport *transport);
    void logMessage(const QString &line);

private:
    friend class Ax25Transport;
    static QString key(int chan, const QString &own, const QString &remote);
    void forget(Ax25Transport *t);
    void registerAll();

    void onEstablished(int chan, const QString &remote, const QString &own, bool isIncoming);
    void onTerminated(int chan, const QString &remote, const QString &own, bool timeout);
    void onData(int chan, const QString &remote, const QString &own, const QByteArray &data);
    void onOutstanding(int chan, const QString &own, const QString &remote, int count);
    void onEngineStopped();

    DirewolfEngine *m_engine;
    QHash<QString, QPointer<Ax25Transport>> m_links;
    QSet<QString> m_listening;        // "chan|CALL"
};
