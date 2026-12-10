/*
 * RadioServer.cpp - the server side of RadioSSH.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "RadioServer.h"
#include "Ax25Link.h"
#include "Callsign.h"
#include "SessionCodec.h"
#include "ShellProcess.h"
#include "TcpTransport.h"
#include "Transport.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHostInfo>
#include <QTcpSocket>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

namespace {
constexpr int HelloTimeoutMs = 60000;      // a packet terminal that says nothing
constexpr int AuthTimeoutMs = 300000;      // the operator may have to accept a host key
constexpr qint64 HighWater = 4096;         // bytes queued on the link before the shell is paused
constexpr int MaxFailures = 5;
constexpr qint64 FailureWindowMs = 15 * 60 * 1000;
} // namespace


// ==== ServerSession ======================================================================

ServerSession::ServerSession(Transport *transport, RadioServer *server, QObject *parent)
    : QObject(parent), m_server(server), m_transport(transport), m_started(QDateTime::currentDateTime())
{
    transport->setParent(this);
    m_codec = new SessionCodec(transport, this);
    connect(m_codec, &SessionCodec::message, this, &ServerSession::onMessage);
    connect(m_codec, &SessionCodec::protocolError, this, &ServerSession::onProtocolError);
    connect(m_codec, &SessionCodec::statsChanged, this, &ServerSession::changed);
    connect(transport, &Transport::closed, this, &ServerSession::onTransportClosed);
    // An ordinary packet terminal sends text, not HELLO: tell at once,
    // rather than when the HELLO timer runs out.  (Connected after the
    // codec, so what it parsed is gone from unparsed().)
    connect(transport, &Transport::received, this, [this] {
        if (m_phase != Phase::Hello || !m_codec) return;
        const QByteArray b = m_codec->unparsed();
        if (b.isEmpty()) return;
        if (quint8(b.at(0)) != rsh::Hello || (b.size() >= 8 && !b.left(8).contains(rsh::magic()))) stray();
    });
    connect(transport, &Transport::drained, this, [this] {
        if (m_paused) {
            m_paused = false;
            if (m_shell) m_shell->setReadingPaused(false);
            if (m_ssh && m_ssh->bytesAvailable() > 0) {
                const QByteArray d = m_ssh->readAll();
                m_codec->sendStream(rsh::Data, d);
                checkBackpressure();
            }
        }
    });

    const ServerConfig &cfg = server->config();
    m_out.setDelay(cfg.outputDelayMs);
    m_out.setMaxSize(2048);
    connect(&m_out, &Batcher::ready, this, &ServerSession::sendOutput);

    m_helloTimer.setSingleShot(true);
    connect(&m_helloTimer, &QTimer::timeout, this, [this] {
        if (m_phase == Phase::Hello) stray();
        else if (m_phase == Phase::Auth) fail(tr("Authentication timed out"));
    });
    m_helloTimer.start(HelloTimeoutMs);

    m_idleTimer.setSingleShot(true);
    connect(&m_idleTimer, &QTimer::timeout, this, [this] {
        kick(tr("Idle for %1 minutes, closing").arg(m_server->config().idleMinutes));
    });
}

ServerSession::~ServerSession()
{
    if (m_shell) {
        m_shell->disconnect(this);
        m_shell->terminate();
    }
}

QString ServerSession::peer() const
{
    return m_transport ? m_transport->peerName() : QString();
}

QString ServerSession::kind() const
{
    return m_transport ? m_transport->kind() : QString();
}

QString ServerSession::modeText() const
{
    switch (m_phase) {
    case Phase::Hello:
    case Phase::Auth: return tr("login");
    case Phase::Shell: return m_lineMode ? tr("shell, line mode") : tr("shell");
    case Phase::Ssh: return tr("SSH relay");
    case Phase::Closing:
    case Phase::Closed: return tr("closing");
    }
    return QString();
}

quint64 ServerSession::bytesIn() const
{
    return m_transport ? m_transport->bytesReceived() : 0;
}

quint64 ServerSession::bytesOut() const
{
    return m_transport ? m_transport->bytesSent() : 0;
}

QVariantMap ServerSession::info() const
{
    return {{QStringLiteral("peer"), m_clientCall.isEmpty() ? peer() : m_clientCall},
            {QStringLiteral("address"), peer()},
            {QStringLiteral("user"), m_user},
            {QStringLiteral("kind"), kind()},
            {QStringLiteral("mode"), modeText()},
            {QStringLiteral("since"), m_started.toString(QStringLiteral("HH:mm:ss"))},
            {QStringLiteral("bytesIn"), qint64(bytesIn())},
            {QStringLiteral("bytesOut"), qint64(bytesOut())},
            {QStringLiteral("auth"), m_authInfo}};
}

void ServerSession::log(const QString &line)
{
    emit logMessage(QStringLiteral("[%1] %2").arg(peer(), line));
}

void ServerSession::touch()
{
    const int minutes = m_server->config().idleMinutes;
    if (minutes > 0 && (m_phase == Phase::Shell || m_phase == Phase::Ssh)) m_idleTimer.start(minutes * 60000);
}

void ServerSession::onProtocolError(const QString &reason)
{
    if (m_phase == Phase::Hello) {
        stray();
        return;
    }
    log(tr("Protocol error: %1").arg(reason));
    finish(reason);
}

void ServerSession::stray()
{
    // Not a RadioSSH client: an operator with an ordinary packet terminal.
    // Say what this station is, in plain text, and hang up.
    log(tr("Not a RadioSSH client; sent the station notice"));
    m_phase = Phase::Closing;
    m_helloTimer.stop();
    if (m_transport) {
        m_transport->send(rsh::strayBanner(m_server->callsign()));
        m_transport->close();
    }
}

void ServerSession::fail(const QString &message)
{
    if (!m_transport || m_phase == Phase::Closing || m_phase == Phase::Closed) return;
    m_phase = Phase::Closing;
    m_helloTimer.stop();
    m_codec->send(rsh::Error, message.toUtf8());
    m_transport->close();
    emit changed();
}

void ServerSession::kick(const QString &reason)
{
    if (!m_transport || m_phase == Phase::Closed) return;
    log(reason);
    if (m_phase != Phase::Closing) {
        m_out.flush();
        m_codec->send(rsh::Error, reason.toUtf8());
    }
    m_phase = Phase::Closing;
    if (m_shell) m_shell->terminate();
    m_transport->close();
    emit changed();
}

void ServerSession::onMessage(quint8 type, const QByteArray &payload)
{
    touch();
    switch (m_phase) {
    case Phase::Hello:
        if (type == rsh::Hello) onHello(payload);
        else stray();
        return;
    case Phase::Auth:
        if (type == rsh::Auth) onAuth(payload);
        else if (type == rsh::Bye) finish(tr("Client left"));
        else fail(tr("Expected AUTH"));
        return;
    case Phase::Shell:
        switch (type) {
        case rsh::Data:
            if (m_shell) m_shell->write(payload);
            return;
        case rsh::Line:
            if (m_shell) {
                if (m_lineMode && m_echoSuppress) m_echo.expect(payload);
                m_shell->write(payload + '\r');
            }
            return;
        case rsh::Resize: {
            quint16 cols = 0, rows = 0;
            if (rsh::decodeSize(payload, &cols, &rows) && m_shell) m_shell->resize(cols, rows);
            return;
        }
        case rsh::LineMode:
            m_lineMode = !payload.isEmpty() && payload.at(0) != 0;
            m_echo.reset();
            emit changed();
            return;
        case rsh::Bye:
            log(tr("Client closed the session"));
            if (m_shell) m_shell->terminate();
            m_phase = Phase::Closing;
            if (m_transport) m_transport->close();
            return;
        default:
            return;
        }
    case Phase::Ssh:
        if (type == rsh::Data) {
            if (m_ssh) m_ssh->write(payload);
        } else if (type == rsh::Bye) {
            if (m_ssh) m_ssh->disconnectFromHost();
        }
        return;
    case Phase::Closing:
    case Phase::Closed:
        return;
    }
}

void ServerSession::onHello(const QByteArray &payload)
{
    if (!rsh::decode(payload, &m_hello)) {
        stray();
        return;
    }
    if (m_hello.version != rsh::ProtocolVersion) {
        fail(tr("Unsupported protocol version %1 (this server speaks %2)").arg(m_hello.version).arg(rsh::ProtocolVersion));
        return;
    }
    m_lineMode = (m_hello.flags & rsh::HelloLineMode) != 0;
    const ServerConfig &cfg = m_server->config();
    const bool radio = m_transport->kind() == QLatin1String("AX.25");

    // Who calls: on the air the link layer says it, and the client must say
    // the same; over TCP only the client can say it.
    m_clientCall = callsign::normalize(m_hello.callsign);
    if (radio && m_clientCall != callsign::normalize(peer())) {
        log(tr("Refused: HELLO says %1, the link says %2").arg(m_hello.callsign, peer()));
        fail(tr("Callsign mismatch: %1 calling as %2").arg(peer(), m_hello.callsign));
        return;
    }
    if (!callsign::isValid(m_clientCall)) {
        fail(tr("Invalid callsign %1").arg(m_hello.callsign));
        return;
    }

    if (m_hello.mode == rsh::Mode::Ssh) {
        if (!cfg.allowSsh) {
            log(tr("SSH mode refused: the relay is off"));
            fail(tr("This server does not relay SSH"));
            return;
        }
        if (!callsign::matchesAny(cfg.sshCallsigns, m_clientCall)) {
            log(tr("SSH mode refused for %1: not in the relay list").arg(m_clientCall));
            fail(tr("%1 may not use the SSH relay of this server").arg(m_clientCall));
            return;
        }
        startSshRelay();
        return;
    }

    if (!cfg.allowShell) {
        fail(tr("This server does not offer shells"));
        return;
    }
    if (m_server->isLockedOut(m_clientCall)) {
        log(tr("Refused: too many failed logins"));
        fail(tr("Too many failed logins from %1, try again later").arg(callsign::base(m_clientCall)));
        return;
    }
    if (m_hello.clientNonce.size() != rsh::NonceSize || !AccountStore::isValidName(m_hello.user)) {
        fail(tr("Invalid login request"));
        return;
    }

    m_phase = Phase::Auth;
    m_helloTimer.start(AuthTimeoutMs);
    m_serverNonce = crypto::randomBytes(rsh::NonceSize);

    rsh::ChallengeMsg c;
    c.serverNonce = m_serverNonce;
    c.methods = rsh::MethodKey | rsh::MethodPassword;   // the same for every name: no account probing
    const Account *a = m_server->accounts().find(m_hello.user);
    if (a && a->hasPassword()) {
        c.salt = a->password.salt;
        c.iterations = a->password.iterations;
    } else {
        c.salt = m_server->fakeSalt(m_hello.user);
        c.iterations = crypto::DefaultIterations;
    }
    c.hostKey = m_server->hostKey().publicKey;
    c.serverCall = m_server->callsign();
    c.hostSignature = crypto::sign(m_server->hostKey(),
                                   crypto::hostMessage(m_clientCall, c.serverCall, m_hello.clientNonce,
                                                       m_serverNonce, c.hostKey));
    c.serverName = QStringLiteral("RadioSSH %1").arg(QCoreApplication::applicationVersion());
    m_codec->send(rsh::Challenge, rsh::encode(c));
    emit changed();
}

void ServerSession::onAuth(const QByteArray &payload)
{
    rsh::AuthMsg auth;
    if (!rsh::decode(payload, &auth)) {
        fail(tr("Invalid AUTH message"));
        return;
    }
    const Account *a = m_server->accounts().find(m_hello.user);
    const QByteArray message = crypto::authMessage(quint8(auth.method), m_clientCall, m_server->callsign(),
                                                   m_hello.user, m_hello.clientNonce, m_serverNonce,
                                                   m_server->hostKey().publicKey);
    bool ok = false;
    QString why;
    if (!a) {
        why = tr("unknown user");
    } else if (!a->enabled) {
        why = tr("account disabled");
    } else if (!callsign::matchesAny(a->callsigns, m_clientCall)) {
        why = tr("callsign %1 not allowed for this account").arg(m_clientCall);
    } else if (auth.method == rsh::AuthMethod::Key) {
        ok = a->hasKey(auth.publicKey) && crypto::verify(auth.publicKey, message, auth.signature);
        why = ok ? tr("key %1").arg(crypto::fingerprint(auth.publicKey)) : tr("key refused");
    } else if (auth.method == rsh::AuthMethod::Password) {
        ok = a->hasPassword() && crypto::checkPasswordProof(a->password, message, auth.proof);
        why = ok ? tr("password") : tr("wrong password");
    }

    if (!ok) {
        m_server->recordFailure(m_clientCall);
        log(tr("Login refused for user %1: %2").arg(m_hello.user, why));
        m_phase = Phase::Closing;
        m_helloTimer.stop();
        m_codec->send(rsh::AuthFail, tr("Authentication failed").toUtf8());
        m_transport->close();
        emit changed();
        return;
    }

    m_server->clearFailures(m_clientCall);
    m_user = m_hello.user;
    m_authInfo = why;
    m_helloTimer.stop();
    log(tr("Logged in as %1 (%2)").arg(m_user, why));

    const bool compress = (m_hello.flags & rsh::HelloCompress) && m_server->config().allowCompression;
    rsh::AuthOkMsg okMsg;
    okMsg.flags = quint8((compress ? rsh::OkCompress : 0) | (m_echoSuppress ? rsh::OkEchoSuppress : 0));
    okMsg.banner = m_server->banner(m_clientCall, m_user);
    m_codec->send(rsh::AuthOk, rsh::encode(okMsg));
    m_codec->setCompression(compress);
    startShell();
}

void ServerSession::startShell()
{
    const Account *a = m_server->accounts().find(m_user);
    ShellProcess::Options o;
    o.cols = m_hello.cols;
    o.rows = m_hello.rows;
    o.term = m_hello.term.isEmpty() ? QStringLiteral("xterm-256color") : m_hello.term;
#ifndef Q_OS_WIN
    // A server run as root never hands out a root shell by default: the
    // account must name the system user, "root" included.
    if (::geteuid() == 0 && (!a || a->systemUser.trimmed().isEmpty())) {
        log(tr("Refused: the server runs as root and account %1 names no system user").arg(m_user));
        fail(tr("Account %1 has no system user on this server; ask its operator").arg(m_user));
        return;
    }
#endif
    if (a) {
        o.systemUser = a->systemUser;
        o.program = a->shell.isEmpty() ? m_server->config().shell : a->shell;
        o.workingDirectory = a->workingDirectory;
    }
    o.environment.insert(QStringLiteral("RADIOSSH_CALLSIGN"), m_clientCall);
    o.environment.insert(QStringLiteral("RADIOSSH_USER"), m_user);

    m_shell = ShellProcess::create(this);
    connect(m_shell, &ShellProcess::output, this, &ServerSession::onShellOutput);
    connect(m_shell, &ShellProcess::finished, this, &ServerSession::onShellFinished);
    QString error;
    if (!m_shell->start(o, &error)) {
        log(tr("Could not start the shell: %1").arg(error));
        delete m_shell;
        m_shell = nullptr;
        fail(tr("The server could not start a shell: %1").arg(error));
        return;
    }
    m_phase = Phase::Shell;
    touch();
    emit changed();
}

void ServerSession::onShellOutput(const QByteArray &data)
{
    const QByteArray out = (m_lineMode && m_echoSuppress) ? m_echo.filter(data) : data;
    if (out.isEmpty()) return;
    m_out.append(out);
}

void ServerSession::sendOutput(const QByteArray &data)
{
    if (!m_transport) return;
    m_codec->sendStream(rsh::Data, data);
    touch();
    checkBackpressure();
}

void ServerSession::checkBackpressure()
{
    if (!m_transport || m_paused) return;
    if (m_transport->pendingBytes() > HighWater) {
        m_paused = true;
        if (m_shell) m_shell->setReadingPaused(true);
    }
}

void ServerSession::onShellFinished(int code)
{
    log(tr("Shell ended (exit code %1)").arg(code));
    m_out.flush();
    if (m_shell) {
        m_shell->deleteLater();
        m_shell = nullptr;
    }
    if (m_transport && m_phase == Phase::Shell) {
        m_codec->send(rsh::Exit, rsh::encodeExit(code));
        m_phase = Phase::Closing;
        m_transport->close();
    }
    emit changed();
}

void ServerSession::startSshRelay()
{
    const ServerConfig &cfg = m_server->config();
    m_ssh = new QTcpSocket(this);
    m_ssh->setReadBufferSize(16384);   // TCP flow control holds back a fast sshd
    m_ssh->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    m_phase = Phase::Ssh;
    m_helloTimer.stop();
    connect(m_ssh, &QTcpSocket::connected, this, [this] {
        log(tr("SSH relay connected to %1:%2").arg(m_server->config().sshHost).arg(m_server->config().sshPort));
        m_codec->send(rsh::SshReady);
        touch();
        emit changed();
    });
    connect(m_ssh, &QTcpSocket::readyRead, this, [this] {
        if (m_paused || !m_transport) return;
        m_codec->sendStream(rsh::Data, m_ssh->readAll());
        touch();
        checkBackpressure();
    });
    connect(m_ssh, &QTcpSocket::disconnected, this, [this] {
        log(tr("SSH relay closed"));
        if (m_transport && m_phase == Phase::Ssh) {
            if (m_ssh->bytesAvailable() > 0) m_codec->sendStream(rsh::Data, m_ssh->readAll());
            m_codec->send(rsh::Exit, rsh::encodeExit(0));
            m_phase = Phase::Closing;
            m_transport->close();
        }
    });
    connect(m_ssh, &QTcpSocket::errorOccurred, this, [this] {
        if (m_ssh->state() == QAbstractSocket::UnconnectedState && m_phase == Phase::Ssh) {
            log(tr("SSH relay: %1").arg(m_ssh->errorString()));
            fail(tr("The server could not reach its SSH daemon: %1").arg(m_ssh->errorString()));
        }
    });
    log(tr("SSH mode: relaying to %1:%2").arg(cfg.sshHost).arg(cfg.sshPort));
    m_ssh->connectToHost(cfg.sshHost, quint16(cfg.sshPort));
}

void ServerSession::onTransportClosed(const QString &reason)
{
    finish(reason);
}

void ServerSession::finish(const QString &why)
{
    if (m_finished) return;
    m_finished = true;
    m_phase = Phase::Closed;
    m_helloTimer.stop();
    m_idleTimer.stop();
    m_out.disconnect(this);
    if (m_shell) {
        m_shell->disconnect(this);
        m_shell->terminate();
    }
    if (m_ssh) {
        m_ssh->disconnect(this);
        m_ssh->abort();
    }
    if (m_transport && m_transport->state() != Transport::State::Closed) m_transport->abort();
    log(tr("Session closed (%1)").arg(why));
    emit changed();
    emit finished(this);
}


// ==== RadioServer =============================================================================

RadioServer::RadioServer(Ax25LinkManager *links, QObject *parent)
    : QObject(parent), m_links(links)
{
    if (links) connect(links, &Ax25LinkManager::incoming, this, &RadioServer::onIncomingAx25);
}

RadioServer::~RadioServer()
{
    stop();
}

void RadioServer::configure(const ServerConfig &config, const QString &stationCall, int channel)
{
    const bool wasRunning = m_running;
    if (wasRunning) stop();
    m_config = config;
    m_callsign = config.effectiveCallsign(stationCall);
    m_channel = channel;
    if (wasRunning) start();
}

bool RadioServer::loadHostKey(QString *error)
{
    if (m_hostKey.isValid()) return true;
    m_hostKey = crypto::loadOrCreateKeyPair(Settings::hostKeyPath(),
                                            QStringLiteral("RadioSSH host key"), error);
    return m_hostKey.isValid();
}

QString RadioServer::hostFingerprint() const
{
    return m_hostKey.isValid() ? crypto::fingerprint(m_hostKey.publicKey) : QString();
}

bool RadioServer::start(QString *error)
{
    if (m_running) return true;
    if (!callsign::isValid(m_callsign)) {
        if (error) *error = tr("Set a valid server callsign first");
        return false;
    }
    QString err;
    if (!loadHostKey(&err)) {
        if (error) *error = tr("Host key: %1").arg(err);
        return false;
    }
    if (!m_accounts.load(&err)) {
        if (error) *error = tr("Accounts: %1").arg(err);
        return false;
    }
    if (m_links) m_links->listen(m_channel, m_callsign);
    if (m_config.tcpEnabled) {
        if (!m_tcp) {
            m_tcp = new TcpListener(this);
            connect(m_tcp, &TcpListener::incoming, this, &RadioServer::onIncomingTcp);
        }
        if (!m_tcp->listen(m_config.tcpAddress, quint16(m_config.tcpPort), &err)) {
            emit logMessage(tr("TCP listener on %1:%2 failed: %3").arg(m_config.tcpAddress).arg(m_config.tcpPort).arg(err));
        } else {
            emit logMessage(tr("Listening on TCP %1").arg(m_tcp->description()));
        }
    }
    m_running = true;
    emit logMessage(tr("Server listening as %1 on channel %2, host key %3")
                        .arg(m_callsign).arg(m_channel).arg(hostFingerprint()));
    if (m_accounts.accounts().isEmpty()) {
        emit logMessage(tr("No account yet: nobody can log in until one is added"));
    }
    emit runningChanged(true);
    return true;
}

void RadioServer::stop()
{
    if (!m_running) return;
    m_running = false;
    if (m_links) m_links->stopListening(m_channel, m_callsign);
    if (m_tcp) m_tcp->stop();
    kickAll(tr("The server is shutting down"));
    emit logMessage(tr("Server stopped"));
    emit runningChanged(false);
}

QString RadioServer::tcpDescription() const
{
    return m_tcp ? m_tcp->description() : QString();
}

QList<ServerSession *> RadioServer::sessions() const
{
    QList<ServerSession *> out;
    for (const auto &s : m_sessions) {
        if (s && s->phase() != ServerSession::Phase::Closed) out << s;
    }
    return out;
}

QVariantList RadioServer::sessionInfo() const
{
    QVariantList out;
    for (ServerSession *s : sessions()) out << s->info();
    return out;
}

void RadioServer::kickAll(const QString &reason)
{
    for (ServerSession *s : sessions()) s->kick(reason);
}

void RadioServer::onIncomingAx25(Ax25Transport *transport)
{
    if (!m_running || callsign::normalize(transport->localName()) != m_callsign) {
        transport->abort();
        return;
    }
    accept(transport);
}

void RadioServer::onIncomingTcp(TcpTransport *transport)
{
    if (!m_running) {
        transport->abort();
        transport->deleteLater();
        return;
    }
    accept(transport);
}

void RadioServer::accept(Transport *transport)
{
    if (sessions().size() >= m_config.maxSessions) {
        emit logMessage(tr("[%1] Refused: %2 session(s) already open").arg(transport->peerName()).arg(m_config.maxSessions));
        transport->setParent(this);
        transport->send(QStringLiteral("\r%1: RadioSSH server busy, try again later.\r").arg(m_callsign).toLatin1());
        connect(transport, &Transport::closed, transport, &QObject::deleteLater);
        transport->close();
        return;
    }
    emit logMessage(tr("[%1] Connection (%2)").arg(transport->peerName(), transport->kind()));
    auto *session = new ServerSession(transport, this, this);
    m_sessions << session;
    connect(session, &ServerSession::logMessage, this, &RadioServer::logMessage);
    connect(session, &ServerSession::changed, this, &RadioServer::sessionsChanged);
    connect(session, &ServerSession::finished, this, [this](ServerSession *s) {
        m_sessions.removeAll(s);
        s->deleteLater();
        emit sessionsChanged();
    });
    emit sessionsChanged();
}

QByteArray RadioServer::fakeSalt(const QString &user) const
{
    // Stable for a name, unpredictable without the host key: a caller cannot
    // tell an unknown name from a known one by its salt.
    return crypto::hmacSha256(m_hostKey.seed, "RSH1-SALT" + user.toUtf8()).left(16);
}

bool RadioServer::isLockedOut(const QString &call) const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    int recent = 0;
    for (qint64 t : m_failures.value(callsign::base(call))) {
        if (now - t < FailureWindowMs) ++recent;
    }
    return recent >= MaxFailures;
}

void RadioServer::recordFailure(const QString &call)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto &list = m_failures[callsign::base(call)];
    list << now;
    while (!list.isEmpty() && now - list.first() > FailureWindowMs) list.removeFirst();
}

void RadioServer::clearFailures(const QString &call)
{
    m_failures.remove(callsign::base(call));
}

QString RadioServer::banner(const QString &peer, const QString &user) const
{
    QString b = m_config.banner;
    b.replace(QLatin1String("%CALL%"), m_callsign);
    b.replace(QLatin1String("%PEER%"), peer);
    b.replace(QLatin1String("%USER%"), user);
    b.replace(QLatin1String("%HOST%"), QHostInfo::localHostName());
    return b;
}
