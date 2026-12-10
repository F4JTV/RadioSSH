/*
 * RadioServer.h - the server side of RadioSSH.
 *
 * Listens on an AX.25 callsign through the embedded modem (and, if asked,
 * on a TCP port for HAMNET or a LAN), checks who calls, and gives each
 * authenticated station a shell behind a pseudo terminal - or, in SSH mode,
 * a relay to the local sshd.
 *
 * One ServerSession per connection; the server owns the host key, the
 * accounts and the brute-force lockout, which sessions consult.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "AccountStore.h"
#include "Crypto.h"
#include "RshProtocol.h"
#include "Settings.h"
#include "StreamTools.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

class Ax25LinkManager;
class Ax25Transport;
class QTcpSocket;
class RadioServer;
class SessionCodec;
class ShellProcess;
class TcpListener;
class TcpTransport;
class Transport;

class ServerSession : public QObject
{
    Q_OBJECT

public:
    enum class Phase { Hello, Auth, Shell, Ssh, Closing, Closed };
    Q_ENUM(Phase)

    ServerSession(Transport *transport, RadioServer *server, QObject *parent = nullptr);
    ~ServerSession() override;

    Phase phase() const { return m_phase; }
    QString peer() const;
    QString clientCall() const { return m_clientCall; }
    QString user() const { return m_user; }
    QString kind() const;          // AX.25 / TCP
    QString modeText() const;      // "shell", "ssh relay", "login"
    QDateTime started() const { return m_started; }
    quint64 bytesIn() const;
    quint64 bytesOut() const;
    QVariantMap info() const;

    // Close with a message to the client.
    void kick(const QString &reason);

signals:
    void finished(ServerSession *session);
    void changed();
    void logMessage(const QString &line);

private:
    void onMessage(quint8 type, const QByteArray &payload);
    void onProtocolError(const QString &reason);
    void onTransportClosed(const QString &reason);
    void onHello(const QByteArray &payload);
    void onAuth(const QByteArray &payload);
    void startShell();
    void startSshRelay();
    void onShellOutput(const QByteArray &data);
    void onShellFinished(int code);
    void sendOutput(const QByteArray &data);
    void checkBackpressure();
    void stray();
    void fail(const QString &message);
    void finish(const QString &why);
    void touch();
    void log(const QString &line);

    RadioServer *m_server;
    QPointer<Transport> m_transport;
    SessionCodec *m_codec = nullptr;
    Phase m_phase = Phase::Hello;
    QDateTime m_started;
    rsh::HelloMsg m_hello;
    QByteArray m_serverNonce;
    QString m_user;
    QString m_clientCall;     // declared in HELLO, checked against the link
    QString m_authInfo;
    bool m_lineMode = false;
    bool m_echoSuppress = true;
    bool m_paused = false;
    bool m_finished = false;
    Batcher m_out;
    EchoSuppressor m_echo;
    ShellProcess *m_shell = nullptr;
    QTcpSocket *m_ssh = nullptr;
    QTimer m_helloTimer;
    QTimer m_idleTimer;
};

class RadioServer : public QObject
{
    Q_OBJECT

public:
    // links may be null: then only TCP (and accept()) bring sessions.
    explicit RadioServer(Ax25LinkManager *links, QObject *parent = nullptr);
    ~RadioServer() override;

    void configure(const ServerConfig &config, const QString &stationCall, int channel);
    const ServerConfig &config() const { return m_config; }

    // Loads the host key (created the first time) and the accounts, then
    // listens.  The AX.25 callsign is registered whenever the modem runs.
    bool start(QString *error = nullptr);
    void stop();
    bool isRunning() const { return m_running; }

    QString callsign() const { return m_callsign; }
    QString tcpDescription() const;
    AccountStore &accounts() { return m_accounts; }
    const crypto::KeyPair &hostKey() const { return m_hostKey; }
    QString hostFingerprint() const;
    bool loadHostKey(QString *error = nullptr);

    QList<ServerSession *> sessions() const;
    QVariantList sessionInfo() const;
    void kickAll(const QString &reason);

    // Hand over a connection (AX.25, TCP, or a test pipe).
    void accept(Transport *transport);

    // For the sessions.
    QByteArray fakeSalt(const QString &user) const;
    bool isLockedOut(const QString &call) const;
    void recordFailure(const QString &call);
    void clearFailures(const QString &call);
    QString banner(const QString &peer, const QString &user) const;

signals:
    void runningChanged(bool running);
    void sessionsChanged();
    void logMessage(const QString &line);

private:
    void onIncomingAx25(Ax25Transport *transport);
    void onIncomingTcp(TcpTransport *transport);

    QPointer<Ax25LinkManager> m_links;
    TcpListener *m_tcp = nullptr;
    ServerConfig m_config;
    QString m_callsign;
    int m_channel = 0;
    bool m_running = false;
    AccountStore m_accounts;
    crypto::KeyPair m_hostKey;
    QList<QPointer<ServerSession>> m_sessions;
    QHash<QString, QList<qint64>> m_failures;   // base callsign -> failure times (ms)
};
