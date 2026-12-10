/*
 * ClientSession.h - the client side of a RadioSSH session.
 *
 * Clear mode: HELLO, check the server's host key (known servers, trust on
 * first use), prove the account with the station key or the password,
 * then carry the terminal: keystrokes (batched) or whole lines out, shell
 * output in.
 *
 * SSH mode: HELLO asking for the relay, then a loopback port bridged onto
 * the link and a libssh session (SshWorker) through it.  The terminal talks
 * to libssh; what crosses the air is the encrypted SSH stream.
 *
 * The session owns its transport and ends with ended(); it is not reused.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Crypto.h"
#include "RshProtocol.h"
#include "Settings.h"
#include "StreamTools.h"

#include <QObject>
#include <QPointer>
#include <QTimer>

class QTcpServer;
class QTcpSocket;
class SessionCodec;
class SshWorker;
class Transport;

class ClientSession : public QObject
{
    Q_OBJECT

public:
    enum class State { Connecting, Handshake, HostCheck, Authenticating, Shell, SshSetup, Ssh, Closing, Closed };
    Q_ENUM(State)

    struct Params
    {
        Profile profile;
        QString myCall;               // our callsign, as on the link
        crypto::KeyPair key;          // clear mode, key method
        QString password;             // clear mode password, or SSH password
        QString sshKeyPassphrase;
        QString knownServersPath;
        QString sshKnownHostsPath;
        int cols = 80;
        int rows = 24;
        int keyBatchMs = 300;
    };

    ClientSession(Transport *transport, const Params &params, QObject *parent = nullptr);
    ~ClientSession() override;

    State state() const { return m_state; }
    bool isActive() const { return m_state == State::Shell || m_state == State::Ssh; }
    bool lineMode() const { return m_lineMode; }
    bool localEcho() const { return m_lineMode && m_echoSuppressed && !m_ssh; }
    bool compressionActive() const;
    QString serverIdentity() const { return m_identity; }
    QString serverFingerprint() const;
    Transport *transport() const { return m_transport; }
    quint64 rawIn() const;
    quint64 rawOut() const;
    quint64 wireIn() const;
    quint64 wireOut() const;

    // Terminal input.  Keys are gathered for keyBatchMs (full mode);
    // sendNow() flushes them and sends at once (Ctrl-C and the like).
    void sendKeys(const QByteArray &data);
    void sendNow(const QByteArray &data);
    // Line mode: one line, sent with CR.  echo: show it locally (not for a
    // password typed at a prompt).
    void sendLine(const QString &line, bool echo);
    void setLineMode(bool on);
    void resize(int cols, int rows);

    // Answer to hostKeyQuestion().
    void answerHostKey(int answer);     // SshWorker::HostKeyAnswer values

    // Leave politely (BYE, then the link comes down).
    void disconnectSession();
    // Tear down now.
    void abort();

signals:
    void stateChanged();
    void output(const QByteArray &data);      // to the terminal
    void status(const QString &text);         // one line for the status bar and the log
    void hostKeyQuestion(const QString &identity, const QString &fingerprint, const QString &keyType,
                         bool changed, bool ssh);
    void statsChanged();
    void ended(const QString &reason);

private:
    void setState(State s);
    void onOpened();
    void onMessage(quint8 type, const QByteArray &payload);
    void onChallenge(const QByteArray &payload);
    void sendAuth();
    void onAuthOk(const QByteArray &payload);
    void onClosed(const QString &reason);
    void startSsh();
    void finish(const QString &reason);
    void flushResize();

    Params m_p;
    QPointer<Transport> m_transport;
    SessionCodec *m_codec = nullptr;
    State m_state = State::Connecting;
    QByteArray m_clientNonce;
    rsh::ChallengeMsg m_challenge;
    QString m_identity;
    bool m_lineMode = true;
    bool m_echoSuppressed = false;
    bool m_finished = false;
    Batcher m_keys;
    QTimer m_resizeTimer;
    QTimer m_handshakeTimer;      // a station that is not a RadioSSH server never answers HELLO
    int m_cols = 80;
    int m_rows = 24;
    int m_sentCols = 0;
    int m_sentRows = 0;

    // SSH mode
    QTcpServer *m_bridge = nullptr;
    QPointer<QTcpSocket> m_bridgeSocket;
    QByteArray m_bridgePending;   // SSH bytes from the server before libssh connected
    QPointer<SshWorker> m_ssh;
};
