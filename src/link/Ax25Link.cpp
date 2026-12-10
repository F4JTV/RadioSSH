/*
 * Ax25Link.cpp - AX.25 connected-mode links through the embedded modem.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Ax25Link.h"
#include "Callsign.h"
#include "DirewolfEngine.h"

namespace {
// How long close() waits for queued data to be acknowledged before taking
// the link down anyway.
constexpr int CloseDrainTimeoutMs = 90000;
constexpr int PollIntervalMs = 800;
} // namespace


// ---- Ax25Transport ------------------------------------------------------------

Ax25Transport::Ax25Transport(Ax25LinkManager *manager, int chan, const QString &own,
                             const QString &remote, const QString &digis, bool incoming)
    : Transport(manager), m_manager(manager), m_chan(chan), m_own(own), m_remote(remote),
      m_digis(digis), m_incoming(incoming)
{
    m_poll.setInterval(PollIntervalMs);
    connect(&m_poll, &QTimer::timeout, this, &Ax25Transport::query);
    m_closeTimer.setSingleShot(true);
    connect(&m_closeTimer, &QTimer::timeout, this, &Ax25Transport::finishClose);
    setState(incoming ? State::Open : State::Connecting);
}

void Ax25Transport::send(const QByteArray &data)
{
    if (state() != State::Open || data.isEmpty()) return;
    m_out.append(data);
    schedulePump();
}

qint64 Ax25Transport::pendingBytes() const
{
    return m_out.size() + m_inFlightBytes;
}

void Ax25Transport::schedulePump()
{
    // Everything sent during one pass of the event loop goes out together:
    // fewer, fuller frames.
    if (m_pumpScheduled) return;
    m_pumpScheduled = true;
    QTimer::singleShot(0, this, [this] {
        m_pumpScheduled = false;
        pump();
    });
}

void Ax25Transport::pump()
{
    if (state() != State::Open && state() != State::Closing) return;
    DirewolfEngine *engine = m_manager->engine();
    const int paclen = m_manager->paclen();
    const int window = m_manager->window();
    while (!m_out.isEmpty() && int(m_inFlight.size()) < window) {
        const QByteArray chunk = m_out.left(paclen);
        if (!engine->linkSend(m_chan, m_own, m_remote, chunk)) {
            // The modem is not running; the manager closes us when it stops.
            break;
        }
        m_out.remove(0, chunk.size());
        m_inFlight.push_back(int(chunk.size()));
        m_inFlightBytes += chunk.size();
        countSent(chunk.size());
    }
    if (!m_inFlight.empty()) {
        query();
        if (!m_poll.isActive()) m_poll.start();
    }
}

void Ax25Transport::query()
{
    if (m_queryBase >= 0) return;        // one question at a time
    if (m_inFlight.empty()) {
        m_poll.stop();
        return;
    }
    m_queryBase = int(m_inFlight.size());
    if (!m_manager->engine()->linkOutstanding(m_chan, m_own, m_remote)) m_queryBase = -1;
}

void Ax25Transport::onOutstanding(int count)
{
    if (m_queryBase < 0) return;
    // Chunks are acknowledged in order: of the m_queryBase chunks that
    // existed when we asked, all but `count` are gone.  Chunks handed over
    // after the question are at the back and were not counted.
    int acked = m_queryBase - count;
    m_queryBase = -1;
    while (acked-- > 0 && !m_inFlight.empty()) {
        m_inFlightBytes -= m_inFlight.front();
        m_inFlight.pop_front();
    }
    if (m_inFlight.empty() && m_out.isEmpty()) {
        m_poll.stop();
        emit drained();
        if (state() == State::Closing) finishClose();
        return;
    }
    pump();
}

void Ax25Transport::onEstablished()
{
    if (state() == State::Connecting) {
        setState(State::Open);
        emit opened();
    }
}

void Ax25Transport::onData(const QByteArray &data)
{
    if (state() == State::Closed) return;
    countReceived(data.size());
    emit received(data);
}

void Ax25Transport::close()
{
    if (state() == State::Closed || state() == State::Closing) return;
    if (state() == State::Connecting) {
        abort();
        return;
    }
    setState(State::Closing);
    if (pendingBytes() == 0) {
        finishClose();
    } else {
        m_closeTimer.start(CloseDrainTimeoutMs);
        pump();
    }
}

void Ax25Transport::finishClose()
{
    m_closeTimer.stop();
    m_poll.stop();
    m_manager->engine()->linkDisconnect(m_chan, m_own, m_remote);
    // The link layer confirms with link_terminated; onTerminated() follows.
}

void Ax25Transport::abort()
{
    if (state() == State::Closed) return;
    m_out.clear();
    m_manager->engine()->linkDisconnect(m_chan, m_own, m_remote);
    onTerminated(tr("Disconnected"));
}

void Ax25Transport::onTerminated(const QString &reason)
{
    if (state() == State::Closed) return;
    setState(State::Closed);
    m_poll.stop();
    m_closeTimer.stop();
    m_out.clear();
    m_inFlight.clear();
    m_inFlightBytes = 0;
    m_manager->forget(this);
    emit closed(reason);
}


// ---- Ax25LinkManager --------------------------------------------------------------

Ax25LinkManager::Ax25LinkManager(DirewolfEngine *engine, QObject *parent)
    : QObject(parent), m_engine(engine)
{
    connect(engine, &DirewolfEngine::linkEstablished, this, &Ax25LinkManager::onEstablished);
    connect(engine, &DirewolfEngine::linkTerminated, this, &Ax25LinkManager::onTerminated);
    connect(engine, &DirewolfEngine::linkData, this, &Ax25LinkManager::onData);
    connect(engine, &DirewolfEngine::linkOutstandingReply, this, &Ax25LinkManager::onOutstanding);
    connect(engine, &DirewolfEngine::started, this, &Ax25LinkManager::registerAll);
    connect(engine, &DirewolfEngine::stopped, this, &Ax25LinkManager::onEngineStopped);
}

Ax25LinkManager::~Ax25LinkManager()
{
    for (const auto &t : std::as_const(m_links)) {
        if (t) m_engine->linkDisconnect(t->m_chan, t->m_own, t->m_remote);
    }
}

QString Ax25LinkManager::key(int chan, const QString &own, const QString &remote)
{
    return QStringLiteral("%1|%2|%3").arg(chan).arg(callsign::normalize(own), callsign::normalize(remote));
}

int Ax25LinkManager::paclen() const
{
    return qBound(16, m_engine->linkPaclen(), 2048);
}

int Ax25LinkManager::window() const
{
    return qBound(2, 2 * m_engine->linkMaxframe(), 32);
}

Ax25Transport *Ax25LinkManager::connectTo(int chan, const QString &ownCall, const QString &remoteCall,
                                          const QString &digipeaters)
{
    const QString own = callsign::normalize(ownCall);
    const QString remote = callsign::normalize(remoteCall);
    const QString digis = callsign::normalizePath(digipeaters);
    const QString k = key(chan, own, remote);
    if (auto old = m_links.value(k)) {
        old->abort();
    }
    auto *t = new Ax25Transport(this, chan, own, remote, digis, false);
    m_links.insert(k, t);
    if (!m_engine->linkConnect(chan, own, remote, digis)) {
        // Report asynchronously so the caller can connect its slots first.
        QPointer<Ax25Transport> guard(t);
        const bool running = m_engine->isRunning();
        QTimer::singleShot(0, t, [guard, running] {
            if (guard) guard->onTerminated(running ? tr("Invalid callsign or path")
                                                   : tr("The modem is not running"));
        });
    } else {
        emit logMessage(tr("Connecting %1 to %2%3").arg(own, remote,
                        digis.isEmpty() ? QString() : tr(" via %1").arg(digis)));
    }
    return t;
}

void Ax25LinkManager::listen(int chan, const QString &ownCall)
{
    const QString own = callsign::normalize(ownCall);
    m_listening.insert(QStringLiteral("%1|%2").arg(chan).arg(own));
    if (m_engine->isRunning()) m_engine->linkRegister(chan, own);
}

void Ax25LinkManager::stopListening(int chan, const QString &ownCall)
{
    const QString own = callsign::normalize(ownCall);
    m_listening.remove(QStringLiteral("%1|%2").arg(chan).arg(own));
    if (m_engine->isRunning()) m_engine->linkUnregister(chan, own);
}

bool Ax25LinkManager::isListening(int chan, const QString &ownCall) const
{
    return m_listening.contains(QStringLiteral("%1|%2").arg(chan).arg(callsign::normalize(ownCall)));
}

void Ax25LinkManager::registerAll()
{
    for (const QString &entry : std::as_const(m_listening)) {
        const int bar = entry.indexOf(QLatin1Char('|'));
        m_engine->linkRegister(entry.left(bar).toInt(), entry.mid(bar + 1));
    }
}

QList<Ax25Transport *> Ax25LinkManager::transports() const
{
    QList<Ax25Transport *> out;
    for (const auto &t : m_links) {
        if (t) out << t;
    }
    return out;
}

void Ax25LinkManager::forget(Ax25Transport *t)
{
    for (auto it = m_links.begin(); it != m_links.end();) {
        if (it.value() == t || !it.value()) it = m_links.erase(it);
        else ++it;
    }
}

void Ax25LinkManager::onEstablished(int chan, const QString &remote, const QString &own, bool isIncoming)
{
    const QString k = key(chan, own, remote);
    if (auto t = m_links.value(k)) {
        if (isIncoming && t->state() != Transport::State::Connecting) {
            // The station connected again: the old link is gone for it.
            t->onTerminated(tr("Superseded by a new connection"));
        } else {
            t->onEstablished();
            emit logMessage(tr("Link up: %1 - %2").arg(own, remote));
            return;
        }
    }
    if (!isIncoming) {
        // An answer to a call we gave up on: take the link down again.
        m_engine->linkDisconnect(chan, own, remote);
        return;
    }
    auto *t = new Ax25Transport(this, chan, callsign::normalize(own), callsign::normalize(remote),
                                QString(), true);
    m_links.insert(k, t);
    emit logMessage(tr("Incoming link: %1 called %2").arg(remote, own));
    emit incoming(t);
}

void Ax25LinkManager::onTerminated(int chan, const QString &remote, const QString &own, bool timeout)
{
    if (auto t = m_links.value(key(chan, own, remote))) {
        const QString reason = timeout
            ? (t->state() == Transport::State::Connecting ? tr("No answer from %1").arg(remote)
                                                          : tr("Link to %1 lost (no acknowledgement)").arg(remote))
            : tr("Disconnected");
        emit logMessage(tr("Link down: %1 - %2 (%3)").arg(own, remote, reason));
        t->onTerminated(reason);
    }
}

void Ax25LinkManager::onData(int chan, const QString &remote, const QString &own, const QByteArray &data)
{
    if (auto t = m_links.value(key(chan, own, remote))) {
        t->onData(data);
    }
}

void Ax25LinkManager::onOutstanding(int chan, const QString &own, const QString &remote, int count)
{
    if (auto t = m_links.value(key(chan, own, remote))) {
        t->onOutstanding(count);
    }
}

void Ax25LinkManager::onEngineStopped()
{
    const auto links = m_links.values();
    for (const auto &t : links) {
        if (t) t->onTerminated(tr("The modem stopped"));
    }
    m_links.clear();
}
