/*
 * ClientSession.cpp - the client side of a RadioSSH session.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ClientSession.h"
#include "Callsign.h"
#include "KnownServers.h"
#include "SessionCodec.h"
#include "SshWorker.h"
#include "Transport.h"

#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>

ClientSession::ClientSession(Transport *transport, const Params &params, QObject *parent)
    : QObject(parent), m_p(params), m_transport(transport)
{
    transport->setParent(this);
    m_cols = params.cols;
    m_rows = params.rows;
    m_lineMode = params.profile.lineMode;
    m_identity = params.profile.transport == QLatin1String("tcp")
                     ? QStringLiteral("%1:%2").arg(params.profile.host).arg(params.profile.port)
                     : callsign::normalize(params.profile.server);

    m_codec = new SessionCodec(transport, this);
    connect(m_codec, &SessionCodec::message, this, &ClientSession::onMessage);
    connect(m_codec, &SessionCodec::protocolError, this, [this](const QString &r) {
        if (m_state == State::Handshake) {
            finish(tr("%1 is not a RadioSSH server").arg(m_identity));
            return;
        }
        finish(tr("Protocol error: %1").arg(r));
    });
    connect(m_codec, &SessionCodec::statsChanged, this, &ClientSession::statsChanged);
    connect(transport, &Transport::opened, this, &ClientSession::onOpened);
    connect(transport, &Transport::closed, this, &ClientSession::onClosed);

    m_keys.setDelay(params.keyBatchMs);
    m_keys.setMaxSize(256);
    connect(&m_keys, &Batcher::ready, this, [this](const QByteArray &d) {
        if (m_state == State::Shell) m_codec->sendStream(rsh::Data, d);
        else if (m_state == State::Ssh && m_ssh) m_ssh->write(d);
    });
    m_resizeTimer.setSingleShot(true);
    m_resizeTimer.setInterval(700);
    connect(&m_resizeTimer, &QTimer::timeout, this, &ClientSession::flushResize);
    m_handshakeTimer.setSingleShot(true);
    m_handshakeTimer.setInterval(params.profile.transport == QLatin1String("tcp") ? 30000 : 180000);
    connect(&m_handshakeTimer, &QTimer::timeout, this, [this] {
        const QByteArray stray = m_codec ? m_codec->unparsed() : QByteArray();
        finish(stray.isEmpty() ? tr("No RadioSSH answer from %1").arg(m_identity)
                               : tr("%1 is not a RadioSSH server (it said: %2)")
                                     .arg(m_identity, QString::fromLatin1(stray.left(60)).simplified()));
    });

    if (transport->isOpen()) QTimer::singleShot(0, this, &ClientSession::onOpened);
    else emit status(tr("Calling %1...").arg(m_identity));
}

ClientSession::~ClientSession()
{
    if (m_ssh) {
        // libssh may be blocked on the socket: closing our end of the
        // bridge makes it return; the thread deletes itself when done.
        m_ssh->disconnect(this);
        m_ssh->requestStop();
        if (m_bridgeSocket) m_bridgeSocket->abort();
        if (m_ssh->wait(3000)) delete m_ssh.data();
    }
}

void ClientSession::setState(State s)
{
    if (m_state == s) return;
    m_state = s;
    emit stateChanged();
}

bool ClientSession::compressionActive() const
{
    return m_codec && m_codec->compression();
}

QString ClientSession::serverFingerprint() const
{
    return m_challenge.hostKey.isEmpty() ? QString() : crypto::fingerprint(m_challenge.hostKey);
}

quint64 ClientSession::rawIn() const { return m_codec ? m_codec->rawIn() : 0; }
quint64 ClientSession::rawOut() const { return m_codec ? m_codec->rawOut() : 0; }
quint64 ClientSession::wireIn() const { return m_codec ? m_codec->wireIn() : 0; }
quint64 ClientSession::wireOut() const { return m_codec ? m_codec->wireOut() : 0; }

void ClientSession::onOpened()
{
    if (m_state != State::Connecting) return;
    const bool ssh = m_p.profile.mode == QLatin1String("ssh");
    if (ssh && !SshWorker::available()) {
        finish(tr("This build of RadioSSH has no SSH support"));
        return;
    }
    m_clientNonce = crypto::randomBytes(rsh::NonceSize);
    rsh::HelloMsg h;
    h.mode = ssh ? rsh::Mode::Ssh : rsh::Mode::Shell;
    h.flags = quint8((m_p.profile.compression && !ssh ? rsh::HelloCompress : 0)
                     | (m_lineMode ? rsh::HelloLineMode : 0));
    h.cols = quint16(m_cols);
    h.rows = quint16(m_rows);
    h.user = m_p.profile.user;
    h.callsign = callsign::normalize(m_p.myCall);
    h.clientNonce = m_clientNonce;
    h.method = m_p.profile.auth == QLatin1String("password") ? rsh::AuthMethod::Password : rsh::AuthMethod::Key;
    m_sentCols = m_cols;
    m_sentRows = m_rows;
    m_codec->send(rsh::Hello, rsh::encode(h));
    m_handshakeTimer.start();
    setState(State::Handshake);
    emit status(ssh ? tr("Link up, asking for the SSH relay...") : tr("Link up, logging in..."));
}

void ClientSession::onMessage(quint8 type, const QByteArray &payload)
{
    switch (type) {
    case rsh::Challenge:
        m_handshakeTimer.stop();
        if (m_state == State::Handshake) onChallenge(payload);
        return;
    case rsh::AuthOk:
        if (m_state == State::Authenticating) onAuthOk(payload);
        return;
    case rsh::AuthFail:
        m_handshakeTimer.stop();
        finish(tr("Login refused: %1").arg(QString::fromUtf8(payload)));
        return;
    case rsh::SshReady:
        m_handshakeTimer.stop();
        if (m_state == State::Handshake) startSsh();
        return;
    case rsh::Data:
        if (m_state == State::Shell) {
            emit output(payload);
        } else if (m_state == State::SshSetup || m_state == State::Ssh) {
            if (m_bridgeSocket) m_bridgeSocket->write(payload);
            else m_bridgePending.append(payload);
        }
        return;
    case rsh::Exit: {
        const qint32 code = rsh::decodeExit(payload);
        if (m_state == State::Shell) finish(tr("Session ended (exit code %1)").arg(code));
        return;
    }
    case rsh::Error:
        emit status(tr("Server: %1").arg(QString::fromUtf8(payload)));
        finish(QString::fromUtf8(payload));
        return;
    default:
        // Text from an ordinary packet node or BBS parses as nonsense.
        if (m_state == State::Handshake) finish(tr("%1 is not a RadioSSH server").arg(m_identity));
        return;
    }
}

void ClientSession::onChallenge(const QByteArray &payload)
{
    if (!rsh::decode(payload, &m_challenge)) {
        finish(tr("Invalid answer from the server"));
        return;
    }
    // The server proves it holds its host key before we say anything else.
    const QByteArray hostMsg = crypto::hostMessage(callsign::normalize(m_p.myCall), m_challenge.serverCall,
                                                   m_clientNonce, m_challenge.serverNonce, m_challenge.hostKey);
    if (!crypto::verify(m_challenge.hostKey, hostMsg, m_challenge.hostSignature)) {
        finish(tr("The server failed to prove its identity (bad host signature)"));
        return;
    }
    if (m_p.profile.transport == QLatin1String("radio")
        && callsign::normalize(m_challenge.serverCall) != callsign::normalize(m_p.profile.server)) {
        finish(tr("Answered by %1 instead of %2").arg(m_challenge.serverCall, m_p.profile.server));
        return;
    }
    KnownServers known(m_p.knownServersPath);
    const QByteArray knownKey = known.lookup(m_identity);
    if (!knownKey.isEmpty() && crypto::constantTimeEqual(knownKey, m_challenge.hostKey)) {
        sendAuth();
        return;
    }
    setState(State::HostCheck);
    emit hostKeyQuestion(m_identity, crypto::fingerprint(m_challenge.hostKey), QStringLiteral("rsh-ed25519"),
                         !knownKey.isEmpty(), false);
}

void ClientSession::answerHostKey(int answer)
{
    if (m_ssh) {
        m_ssh->answerHostKey(answer);
        return;
    }
    if (m_state != State::HostCheck) return;
    if (answer == SshWorker::Reject) {
        finish(tr("Host key refused"));
        return;
    }
    if (answer == SshWorker::AcceptSave) {
        KnownServers known(m_p.knownServersPath);
        QString error;
        if (!known.add(m_identity, m_challenge.hostKey, &error)) emit status(tr("Could not save the host key: %1").arg(error));
    }
    sendAuth();
}

void ClientSession::sendAuth()
{
    rsh::AuthMsg a;
    const bool password = m_p.profile.auth == QLatin1String("password");
    a.method = password ? rsh::AuthMethod::Password : rsh::AuthMethod::Key;
    const QByteArray msg = crypto::authMessage(quint8(a.method), callsign::normalize(m_p.myCall), m_challenge.serverCall,
                                               m_p.profile.user, m_clientNonce, m_challenge.serverNonce,
                                               m_challenge.hostKey);
    if (password) {
        if (!(m_challenge.methods & rsh::MethodPassword)) {
            finish(tr("The server does not accept passwords"));
            return;
        }
        a.proof = crypto::passwordProof(m_p.password, m_challenge.salt, m_challenge.iterations, msg);
    } else {
        if (!m_p.key.isValid()) {
            finish(tr("No station key"));
            return;
        }
        a.publicKey = m_p.key.publicKey;
        a.signature = crypto::sign(m_p.key, msg);
    }
    m_p.password.fill(QLatin1Char(' '));
    m_p.password.clear();
    m_codec->send(rsh::Auth, rsh::encode(a));
    setState(State::Authenticating);
    emit status(tr("Authenticating as %1 (%2)...").arg(m_p.profile.user, password ? tr("password") : tr("key")));
}

void ClientSession::onAuthOk(const QByteArray &payload)
{
    rsh::AuthOkMsg ok;
    rsh::decode(payload, &ok);
    m_codec->setCompression(ok.flags & rsh::OkCompress);
    m_echoSuppressed = ok.flags & rsh::OkEchoSuppress;
    if (!ok.banner.isEmpty()) {
        QByteArray b = ok.banner.toUtf8();
        b.replace("\r\n", "\n");
        b.replace('\n', "\r\n");
        emit output("\x1b[1m" + b + "\x1b[0m\r\n");
    }
    setState(State::Shell);
    emit status(tr("Connected to %1 as %2%3").arg(m_identity, m_p.profile.user,
                compressionActive() ? tr(", compressed") : QString()));
    if (m_cols != m_sentCols || m_rows != m_sentRows) flushResize();
}

void ClientSession::startSsh()
{
    setState(State::SshSetup);
    m_bridge = new QTcpServer(this);
    if (!m_bridge->listen(QHostAddress::LocalHost, 0)) {
        finish(tr("Cannot open the local SSH bridge: %1").arg(m_bridge->errorString()));
        return;
    }
    connect(m_bridge, &QTcpServer::newConnection, this, [this] {
        QTcpSocket *s = m_bridge->nextPendingConnection();
        if (!s) return;
        if (m_bridgeSocket) {        // only libssh may connect, and only once
            s->abort();
            s->deleteLater();
            return;
        }
        m_bridge->close();
        m_bridgeSocket = s;
        s->setParent(this);
        s->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        connect(s, &QTcpSocket::readyRead, this, [this] {
            if (m_bridgeSocket && m_transport) m_codec->sendStream(rsh::Data, m_bridgeSocket->readAll());
        });
        connect(s, &QTcpSocket::disconnected, this, [this] {
            if (m_state == State::Ssh || m_state == State::SshSetup) disconnectSession();
        });
        if (!m_bridgePending.isEmpty()) {
            s->write(m_bridgePending);
            m_bridgePending.clear();
        }
    });

    SshWorker::Params sp;
    sp.port = m_bridge->serverPort();
    sp.user = m_p.profile.sshUser;
    sp.password = m_p.password;
    sp.keyFile = m_p.profile.sshAuth == QLatin1String("key") ? m_p.profile.sshKeyFile : QString();
    sp.keyPassphrase = m_p.sshKeyPassphrase;
    sp.knownHostsFile = m_p.sshKnownHostsPath;
    sp.hostIdentity = m_identity;
    sp.cols = m_cols;
    sp.rows = m_rows;
    m_p.password.clear();
    m_ssh = new SshWorker(sp);
    connect(m_ssh, &QThread::finished, m_ssh, &QObject::deleteLater);
    connect(m_ssh, &SshWorker::output, this, &ClientSession::output);
    connect(m_ssh, &SshWorker::status, this, &ClientSession::status);
    connect(m_ssh, &SshWorker::hostKeyQuestion, this,
            [this](const QString &fp, const QString &type, bool changed) {
                emit hostKeyQuestion(m_identity, fp, type, changed, true);
            });
    connect(m_ssh, &SshWorker::ready, this, [this] {
        setState(State::Ssh);
        emit status(tr("SSH session open on %1 (encrypted)").arg(m_identity));
        if (m_cols != m_sentCols || m_rows != m_sentRows) flushResize();
    });
    connect(m_ssh, &SshWorker::ended, this, [this](const QString &reason, int) {
        if (m_codec && m_transport && m_transport->isOpen()) m_codec->send(rsh::Bye);
        finish(reason);
    });
    m_ssh->start();
    emit status(tr("Relay ready, starting SSH (this takes a while on the air)..."));
}

void ClientSession::sendKeys(const QByteArray &data)
{
    if (m_state != State::Shell && m_state != State::Ssh) return;
    m_keys.append(data);
}

void ClientSession::sendNow(const QByteArray &data)
{
    if (m_state != State::Shell && m_state != State::Ssh) return;
    m_keys.append(data);
    m_keys.flush();
}

void ClientSession::sendLine(const QString &line, bool echo)
{
    if (m_state == State::Shell) {
        m_keys.flush();
        const QByteArray bytes = line.toUtf8();
        if (echo && localEcho()) emit output(bytes + "\r\n");
        m_codec->sendStream(rsh::Line, bytes);
    } else if (m_state == State::Ssh) {
        m_keys.flush();
        m_ssh->write(line.toUtf8() + '\r');
    }
}

void ClientSession::setLineMode(bool on)
{
    if (m_lineMode == on) return;
    m_lineMode = on;
    if (m_state == State::Shell) {
        m_keys.flush();
        m_codec->send(rsh::LineMode, QByteArray(1, on ? '\x01' : '\x00'));
    }
    emit stateChanged();
}

void ClientSession::resize(int cols, int rows)
{
    if (cols < 10 || rows < 2) return;
    m_cols = cols;
    m_rows = rows;
    if (isActive()) m_resizeTimer.start();
}

void ClientSession::flushResize()
{
    if (m_cols == m_sentCols && m_rows == m_sentRows) return;
    if (m_state == State::Shell) {
        m_codec->send(rsh::Resize, rsh::encodeSize(quint16(m_cols), quint16(m_rows)));
    } else if (m_state == State::Ssh && m_ssh) {
        m_ssh->resize(m_cols, m_rows);
    } else {
        return;
    }
    m_sentCols = m_cols;
    m_sentRows = m_rows;
}

void ClientSession::disconnectSession()
{
    if (m_finished) return;
    if (m_state == State::Connecting) {
        abort();
        return;
    }
    m_keys.flush();
    if (m_ssh) m_ssh->requestStop();
    if (m_transport && m_transport->isOpen()) {
        m_codec->send(rsh::Bye);
        setState(State::Closing);
        emit status(tr("Disconnecting..."));
        m_transport->close();
    } else {
        finish(tr("Disconnected"));
    }
}

void ClientSession::abort()
{
    if (m_transport) m_transport->abort();
    finish(tr("Disconnected"));
}

void ClientSession::onClosed(const QString &reason)
{
    finish(reason);
}

void ClientSession::finish(const QString &reason)
{
    if (m_finished) return;
    m_finished = true;
    m_keys.disconnect(this);
    m_resizeTimer.stop();
    m_handshakeTimer.stop();
    if (m_ssh) m_ssh->requestStop();
    if (m_bridgeSocket) m_bridgeSocket->abort();
    if (m_transport && m_transport->state() != Transport::State::Closed) {
        if (m_transport->isOpen()) m_transport->close();
        else m_transport->abort();
    }
    setState(State::Closed);
    emit status(reason);
    emit ended(reason);
}
