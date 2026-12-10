/*
 * LoopbackTransport.h - two transports joined back to back, in memory.
 *
 * For the tests: a client session and a server session talk through it
 * exactly as they would through a radio link, minus the radio.  Delivery is
 * asynchronous (next pass of the event loop), as on a real link.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Transport.h"

#include <QPointer>
#include <QTimer>
#include <utility>

class LoopbackTransport : public Transport
{
    Q_OBJECT

public:
    LoopbackTransport(const QString &local, const QString &peer, QObject *parent = nullptr)
        : Transport(parent), m_local(local), m_peer(peer)
    {
        setState(State::Open);
    }

    // Two open ends; data written to one is received by the other.
    static std::pair<LoopbackTransport *, LoopbackTransport *> pair(const QString &a, const QString &b,
                                                                    QObject *parent = nullptr)
    {
        auto *x = new LoopbackTransport(a, b, parent);
        auto *y = new LoopbackTransport(b, a, parent);
        x->m_other = y;
        y->m_other = x;
        return {x, y};
    }

    void send(const QByteArray &data) override
    {
        if (state() != State::Open || !m_other) return;
        countSent(data.size());
        QPointer<LoopbackTransport> other = m_other;
        QTimer::singleShot(0, other, [other, data] {
            if (other && other->state() == State::Open) {
                other->countReceived(data.size());
                emit other->received(data);
            }
        });
    }

    void close() override { shut(tr("Disconnected")); }
    void abort() override { shut(tr("Disconnected")); }
    qint64 pendingBytes() const override { return 0; }
    QString peerName() const override { return m_peer; }
    QString localName() const override { return m_local; }
    QString kind() const override { return QStringLiteral("Loopback"); }

private:
    void shut(const QString &reason)
    {
        if (state() == State::Closed) return;
        setState(State::Closed);
        QPointer<LoopbackTransport> other = m_other;
        QTimer::singleShot(0, this, [this, reason] { emit closed(reason); });
        if (other) {
            QTimer::singleShot(0, other, [other, reason] {
                if (other && other->state() != State::Closed) {
                    other->setState(State::Closed);
                    emit other->closed(reason);
                }
            });
        }
    }

    QString m_local;
    QString m_peer;
    QPointer<LoopbackTransport> m_other;
};
