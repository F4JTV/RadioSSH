/*
 * AppController.cpp - what the QML interface sees of the program.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AppController.h"
#include "AndroidNotify.h"
#include "AndroidPtt.h"
#include "AndroidUi.h"
#include "AudioDevices.h"
#include "Ax25Link.h"
#include "Callsign.h"
#include "ClientSession.h"
#include "DirewolfEngine.h"
#include "KnownServers.h"
#include "LogModel.h"
#include "ModemRuntime.h"
#include "SshWorker.h"
#include "TcpTransport.h"
#include "TerminalEmulator.h"

#ifdef RADIOSSH_HAS_SERVER
#include "AccountStore.h"
#include "RadioServer.h"
#endif

#include <QClipboard>
#include <QDateTime>
#include <QFile>
#include <QRegularExpression>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>
#include <QUuid>

#if !defined(Q_OS_WIN)
#include <unistd.h>
#endif

namespace {
QString human(quint64 bytes)
{
    if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024) return QStringLiteral("%1 kB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 2);
}
} // namespace

AppController::AppController(QObject *parent)
    : QObject(parent)
{
    m_settings = Settings::load();
    m_log = new LogModel(this);
    m_term = new TerminalEmulator(80, 24, this);
    m_term->setScrollbackLimit(m_settings.terminal.scrollback);
    m_engine = new DirewolfEngine(this);
    m_links = new Ax25LinkManager(m_engine, this);

    connect(m_engine, &DirewolfEngine::stateChanged, this, &AppController::modemChanged);
    connect(m_engine, &DirewolfEngine::started, this, [this] {
        logLine(QStringLiteral("modem"), QStringLiteral("ok"),
                tr("Modem running: %1").arg(modemDescription()));
        emit modemChanged();
    });
    connect(m_engine, &DirewolfEngine::startFailed, this, [this](const QString &reason) {
        logLine(QStringLiteral("modem"), QStringLiteral("error"), tr("The modem could not start: %1").arg(reason));
        emit announce(tr("Modem"), tr("The modem could not start:\n%1").arg(reason));
        emit modemChanged();
    });
    connect(m_engine, &DirewolfEngine::stopped, this, [this](bool afterFault) {
        logLine(QStringLiteral("modem"), afterFault ? QStringLiteral("error") : QStringLiteral("info"),
                afterFault ? tr("The modem stopped after a fault") : tr("Modem stopped"));
        m_dcd = m_ptt = false;
        emit channelChanged();
        emit modemChanged();
        if (m_restartModem) {
            m_restartModem = false;
            startModemNow();
        }
    });
    connect(m_engine, &DirewolfEngine::faulted, this, [this](int, const QString &reason) {
        emit announce(tr("Modem"), tr("The modem stopped:\n%1").arg(reason));
    });
    connect(m_engine, &DirewolfEngine::logMessage, this, [this](DirewolfEngine::LogLevel level, const QString &line) {
        static const char *names[] = {"info", "error", "rx", "info", "tx", "info"};
        if (level == DirewolfEngine::Debug || level == DirewolfEngine::Decoded) return;
        logLine(QStringLiteral("modem"), QString::fromLatin1(names[qBound(0, int(level), 5)]), line);
    });
    connect(m_engine, &DirewolfEngine::dcdChanged, this, [this](int, bool on) { m_dcd = on; emit channelChanged(); });
    connect(m_engine, &DirewolfEngine::pttChanged, this, [this](int, bool on) { m_ptt = on; emit channelChanged(); });
    connect(m_links, &Ax25LinkManager::logMessage, this, [this](const QString &l) {
        logLine(QStringLiteral("link"), QStringLiteral("info"), l);
    });

    connect(m_term, &TerminalEmulator::bell, this, [this] { if (m_settings.terminal.bell) emit bell(); });
    connect(m_term, &TerminalEmulator::reply, this, [this](const QByteArray &d) {
        if (m_session) m_session->sendNow(d);
    });
    connect(m_term, &TerminalEmulator::changed, this, [this] { m_promptTimer.start(); });
    m_promptTimer.setSingleShot(true);
    m_promptTimer.setInterval(120);
    connect(&m_promptTimer, &QTimer::timeout, this, &AppController::checkPasswordPrompt);

#ifdef RADIOSSH_HAS_SERVER
    m_server = new RadioServer(m_links, this);
    connect(m_server, &RadioServer::logMessage, this, [this](const QString &l) {
        logLine(QStringLiteral("server"), l.contains(QLatin1String("refused"), Qt::CaseInsensitive)
                                              || l.contains(QLatin1String("Refused")) ? QStringLiteral("warn")
                                                                                    : QStringLiteral("info"), l);
    });
    connect(m_server, &RadioServer::runningChanged, this, &AppController::serverChanged);
    connect(m_server, &RadioServer::sessionsChanged, this, &AppController::serverSessionsChanged);
    applyServerConfig();
#endif
}

AppController::~AppController()
{
    if (m_session) {
        m_session->disconnect(this);
        m_session->abort();
    }
#ifdef RADIOSSH_HAS_SERVER
    if (m_server) m_server->stop();
#endif
}

void AppController::setOverrides(bool noModem, const QString &modemConf)
{
    m_noModem = noModem;
    m_modemConfOverride = modemConf;
}

void AppController::startup()
{
    QString error;
    m_key = crypto::loadOrCreateKeyPair(Settings::clientKeyPath(),
                                        QStringLiteral("%1 RadioSSH").arg(myCall()), &error);
    if (!m_key.isValid()) {
        logLine(QStringLiteral("session"), QStringLiteral("error"), tr("Station key: %1").arg(error));
    }
    emit keysChanged();
    logLine(QStringLiteral("session"), QStringLiteral("info"),
            tr("RadioSSH %1, Dire Wolf %2%3").arg(version(), direwolfVersion(),
               sshAvailable() ? tr(", libssh %1").arg(sshVersion()) : tr(", no SSH support")));
    if (!m_settings.configured) {
        emit announce(tr("Welcome"),
                      tr("Set your callsign, the sound card and the PTT in Settings before the first call."));
    }
    if (!m_noModem && m_settings.radio.modem.autoStart && m_settings.configured) startModemNow();
#ifdef RADIOSSH_HAS_SERVER
    if (m_settings.server.enabled) {
        const QString why = startServer();
        if (!why.isEmpty()) logLine(QStringLiteral("server"), QStringLiteral("error"), why);
    }
#endif
    // Demonstrations and interface checks: connect to a profile at start,
    // then type a line once the shell is open.
    const QString autoConnect = qEnvironmentVariable("RADIOSSH_AUTOCONNECT");
    if (!autoConnect.isEmpty()) {
        QTimer::singleShot(300, this, [this, autoConnect] {
            const QString why = connectProfile(autoConnect, QString());
            if (!why.isEmpty()) logLine(QStringLiteral("session"), QStringLiteral("error"), why);
            const QString line = qEnvironmentVariable("RADIOSSH_DEMO_LINE");
            if (line.isEmpty() || !m_session) return;
            connect(m_session, &ClientSession::stateChanged, this, [this, line] {
                if (m_session && m_session->isActive())
                    QTimer::singleShot(400, this, [this, line] { sendLine(line, false); });
            });
        });
    }
}

void AppController::logLine(const QString &source, const QString &level, const QString &text)
{
    m_log->add(source, level, text);
}

void AppController::setStatus(const QString &s)
{
    if (m_status == s) return;
    m_status = s;
    emit statusChanged();
}

// ==== General ====================================================================

QString AppController::version() const { return QStringLiteral(RADIOSSH_VERSION); }

QString AppController::platform() const
{
    const QString forced = qEnvironmentVariable("RADIOSSH_PLATFORM");
    if (!forced.isEmpty()) return forced;
#if defined(Q_OS_ANDROID)
    return QStringLiteral("android");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#else
    return QStringLiteral("linux");
#endif
}

bool AppController::mobile() const { return platform() == QLatin1String("android"); }
QString AppController::direwolfVersion() const { return DirewolfEngine::direwolfVersion(); }
bool AppController::sshAvailable() const { return SshWorker::available(); }
QString AppController::sshVersion() const { return SshWorker::libraryVersion(); }

bool AppController::hasServer() const
{
#ifdef RADIOSSH_HAS_SERVER
    return platform() != QLatin1String("android");
#else
    return false;
#endif
}

bool AppController::runningAsRoot() const
{
#if defined(Q_OS_WIN)
    return false;
#else
    return ::geteuid() == 0;
#endif
}

QString AppController::monoFamily() const
{
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

bool AppController::flatRendering() const
{
    return qEnvironmentVariable("QT_QUICK_BACKEND") == QLatin1String("software");
}

QString AppController::configFolder() const
{
    return QDir::toNativeSeparators(RadioConfig::configDir());
}

QVariantList AppController::profiles() const
{
    QVariantList out;
    for (const Profile &p : m_settings.profiles) out << p.toJson().toVariantMap();
    return out;
}

QObject *AppController::log() const { return m_log; }
QObject *AppController::terminal() const { return m_term; }

QString AppController::saveConfig(const QVariantMap &map)
{
    Settings next = Settings::fromMap(map);
    next.profiles = m_settings.profiles;          // profiles are saved on their own
    next.ui.lastProfile = m_settings.ui.lastProfile;
    const QString call = callsign::normalize(next.radio.station.callsign);
    if (!callsign::isValid(call)) {
        return tr("\"%1\" is not a valid callsign (letters and digits, up to six, optional -SSID 1-15).")
            .arg(next.radio.station.callsign);
    }
    next.radio.station.callsign = call;
    const bool modemChangedNow = QJsonObject(next.radio.modem.toJson()) != QJsonObject(m_settings.radio.modem.toJson())
                                 || QJsonObject(next.link.toJson()) != QJsonObject(m_settings.link.toJson())
                                 || next.radio.station.callsign != m_settings.radio.station.callsign;
    QString error;
    if (!next.save(QString(), &error)) return tr("Cannot save the settings: %1").arg(error);
    m_settings = Settings::load();
    m_term->setScrollbackLimit(m_settings.terminal.scrollback);
    emit configChanged();
    logLine(QStringLiteral("session"), QStringLiteral("ok"), tr("Settings saved"));
#ifdef Q_OS_ANDROID
    androidui::keepScreenOn(m_settings.ui.keepScreenOn);
#endif
#ifdef RADIOSSH_HAS_SERVER
    applyServerConfig();
#endif
    if (!m_noModem && modemChangedNow) {
        if (m_engine->state() == DirewolfEngine::State::Running) {
            logLine(QStringLiteral("modem"), QStringLiteral("info"), tr("Restarting the modem with the new settings"));
            m_restartModem = true;
            m_engine->stop();
        } else if (m_engine->state() == DirewolfEngine::State::Stopped && m_settings.radio.modem.autoStart) {
            startModemNow();
        }
    }
    return QString();
}

// ==== Modem ====================================================================================

QString AppController::modemState() const
{
    switch (m_engine->state()) {
    case DirewolfEngine::State::Stopped: return QStringLiteral("stopped");
    case DirewolfEngine::State::Starting: return QStringLiteral("starting");
    case DirewolfEngine::State::Running: return QStringLiteral("running");
    case DirewolfEngine::State::Stopping: return QStringLiteral("stopping");
    }
    return QString();
}

QString AppController::modemDescription() const
{
    if (!m_engine->isRunning()) return QString();
    return m_engine->channelDescription(m_settings.radio.modem.channel);
}

void AppController::startModem()
{
    if (m_engine->state() == DirewolfEngine::State::Stopped) startModemNow();
}

void AppController::stopModem()
{
    m_restartModem = false;
    m_engine->stop();
}

void AppController::startModemNow()
{
    QString error;
    const QString conf = m_modemConfOverride.isEmpty() ? modemruntime::configFileFor(m_settings, &error)
                                                       : m_modemConfOverride;
    if (conf.isEmpty()) {
        logLine(QStringLiteral("modem"), QStringLiteral("error"), error);
        emit announce(tr("Modem"), error);
        return;
    }
    logLine(QStringLiteral("modem"), QStringLiteral("info"), tr("Starting the modem (%1)").arg(QDir::toNativeSeparators(conf)));
    m_engine->start(conf);
}

// ==== Profiles and session =============================================================================

QVariantMap AppController::newProfile() const
{
    Profile p;
    p.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    p.name.clear();
    p.user = QString();
    return p.toJson().toVariantMap();
}

QVariantMap AppController::profile(const QString &id) const
{
    const Profile *p = m_settings.profile(id);
    return p ? p->toJson().toVariantMap() : QVariantMap();
}

QString AppController::saveProfile(const QVariantMap &map)
{
    Profile p = Profile::fromJson(QJsonObject::fromVariantMap(map));
    if (p.transport == QLatin1String("radio") && !callsign::isValid(p.server))
        return tr("The server callsign is not valid.");
    if (p.transport == QLatin1String("tcp") && p.host.isEmpty())
        return tr("Give the server's host name or address.");
    if (p.mode == QLatin1String("shell") && p.user.trimmed().isEmpty())
        return tr("Give the account name on the server.");
    if (p.mode == QLatin1String("ssh") && p.sshUser.trimmed().isEmpty())
        return tr("Give the SSH user name.");
    if (p.mode == QLatin1String("ssh") && p.sshAuth == QLatin1String("key") && !QFileInfo(p.sshKeyFile).isFile())
        return tr("The SSH key file does not exist.");
    if (p.name.trimmed().isEmpty()) p.name = p.transport == QLatin1String("tcp") ? p.host : p.server;
    bool replaced = false;
    for (Profile &q : m_settings.profiles) {
        if (q.id == p.id) {
            q = p;
            replaced = true;
        }
    }
    if (!replaced) m_settings.profiles << p;
    QString error;
    if (!m_settings.save(QString(), &error)) return tr("Cannot save: %1").arg(error);
    emit configChanged();
    return QString();
}

void AppController::deleteProfile(const QString &id)
{
    for (int i = 0; i < m_settings.profiles.size(); ++i) {
        if (m_settings.profiles.at(i).id == id) {
            m_settings.profiles.removeAt(i);
            break;
        }
    }
    m_settings.save();
    emit configChanged();
}

QString AppController::profileSecret(const QString &id) const
{
    const Profile *p = m_settings.profile(id);
    if (!p) return QString();
    if (p->mode == QLatin1String("ssh")) return p->sshAuth == QLatin1String("key") ? QStringLiteral("passphrase") : QStringLiteral("ssh-password");
    return p->auth == QLatin1String("password") ? QStringLiteral("password") : QString();
}

QString AppController::connectProfile(const QString &id, const QString &secret)
{
    if (m_session) return tr("A session is already open; disconnect it first.");
    const Profile *pp = m_settings.profile(id);
    if (!pp) return tr("No such connection.");
    const Profile p = *pp;
    if (!callsign::isValid(myCall())) return tr("Set your callsign in Settings first.");
    if (p.mode == QLatin1String("ssh") && !sshAvailable()) return tr("This build has no SSH support.");
    if (p.mode == QLatin1String("shell") && p.auth == QLatin1String("key") && !m_key.isValid())
        return tr("The station key could not be loaded; see the log.");

    Transport *t = nullptr;
    if (p.transport == QLatin1String("tcp")) {
        t = new TcpTransport(p.host, quint16(p.port));
    } else {
        if (!m_engine->isRunning()) return tr("The modem is not running: start it first.");
        t = m_links->connectTo(m_settings.radio.modem.channel, myCall(), p.server, p.path);
    }

    ClientSession::Params params;
    params.profile = p;
    params.myCall = myCall();
    params.key = m_key;
    if (p.mode == QLatin1String("ssh") && p.sshAuth == QLatin1String("key")) params.sshKeyPassphrase = secret;
    else params.password = secret;
    params.knownServersPath = Settings::knownServersPath();
    params.sshKnownHostsPath = Settings::sshKnownHostsPath();
    params.cols = m_term->cols();
    params.rows = m_term->rows();
    params.keyBatchMs = m_settings.terminal.keyBatchMs;

    m_session = new ClientSession(t, params, this);
    m_sessionTitle = p.name;
    m_sessionSsh = p.mode == QLatin1String("ssh");
    m_lineMode = p.lineMode;
    connect(m_session, &ClientSession::output, m_term, &TerminalEmulator::feed);
    connect(m_session, &ClientSession::status, this, [this](const QString &s) {
        setStatus(s);
        logLine(QStringLiteral("session"), QStringLiteral("info"), s);
    });
    connect(m_session, &ClientSession::stateChanged, this, [this] {
        emit sessionChanged();
        if (m_session && m_session->isActive()) emit attention();
    });
    connect(m_session, &ClientSession::statsChanged, this, &AppController::statsChanged);
    connect(m_session, &ClientSession::hostKeyQuestion, this, &AppController::hostKeyQuestion);
    connect(m_session, &ClientSession::ended, this, &AppController::onSessionEnded);
    m_settings.ui.lastProfile = id;
    m_settings.save();
    m_term->feed(QStringLiteral("\r\n\x1b[2m--- %1: %2 %3 ---\x1b[0m\r\n")
                     .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")), p.name,
                          m_sessionSsh ? tr("(SSH, encrypted)") : tr("(clear text)"))
                     .toUtf8());
#ifdef Q_OS_ANDROID
    if (m_settings.ui.keepRunning) androidui::startKeepAlive();
#endif
    emit sessionChanged();
    emit statsChanged();
    return QString();
}

void AppController::onSessionEnded(const QString &reason)
{
    if (!m_session) return;
    logLine(QStringLiteral("session"), reason.contains(QLatin1String("exit code 0")) || reason == tr("Disconnected")
                                           ? QStringLiteral("info") : QStringLiteral("warn"), reason);
    m_term->feed(QStringLiteral("\r\n\x1b[2m--- %1 ---\x1b[0m\r\n").arg(reason).toUtf8());
    m_session->deleteLater();
    m_session = nullptr;
    m_passwordPrompt = false;
    emit passwordPromptChanged();
    setStatus(reason);
#ifdef Q_OS_ANDROID
    androidui::stopKeepAlive();
    if (QGuiApplication::applicationState() != Qt::ApplicationActive)
        androidnotify::show(QStringLiteral("RadioSSH"), reason);
#endif
    emit sessionChanged();
    emit sessionEnded(reason);
    emit attention();
}

QString AppController::sessionState() const
{
    if (!m_session) return QStringLiteral("idle");
    switch (m_session->state()) {
    case ClientSession::State::Connecting: return QStringLiteral("connecting");
    case ClientSession::State::Handshake: return QStringLiteral("handshake");
    case ClientSession::State::HostCheck: return QStringLiteral("hostcheck");
    case ClientSession::State::Authenticating: return QStringLiteral("login");
    case ClientSession::State::Shell: return QStringLiteral("shell");
    case ClientSession::State::SshSetup: return QStringLiteral("ssh-setup");
    case ClientSession::State::Ssh: return QStringLiteral("ssh");
    case ClientSession::State::Closing: return QStringLiteral("closing");
    case ClientSession::State::Closed: return QStringLiteral("idle");
    }
    return QStringLiteral("idle");
}

bool AppController::sessionActive() const { return m_session && m_session->isActive(); }
bool AppController::sessionBusy() const { return !m_session.isNull(); }
bool AppController::compressionActive() const { return m_session && m_session->compressionActive(); }

void AppController::setLineMode(bool on)
{
    if (m_lineMode == on) return;
    m_lineMode = on;
    if (m_session) m_session->setLineMode(on);
    emit sessionChanged();
}

QString AppController::statsText() const
{
    if (!m_session) return QString();
    const quint64 wo = m_session->wireOut(), wi = m_session->wireIn();
    QString s = tr("TX %1  RX %2").arg(human(wo), human(wi));
    const quint64 ri = m_session->rawIn();
    if (m_session->compressionActive() && ri > 0 && wi > 0) {
        s += tr("  (deflate %1%)").arg(qRound(100.0 * double(wi) / double(ri)));
    }
    return s;
}

void AppController::terminalInput(const QByteArray &data)
{
    if (!m_session || !m_session->isActive()) return;
    // A lone control key (Ctrl-C, Ctrl-D, Ctrl-Z) goes at once.
    if (data.size() == 1 && quint8(data.at(0)) < 0x20 && data.at(0) != '\r' && data.at(0) != '\t')
        m_session->sendNow(data);
    else
        m_session->sendKeys(data);
}

void AppController::sendLine(const QString &line, bool hidden)
{
    if (!m_session || !m_session->isActive()) return;
    m_session->sendLine(line, !hidden);
    if (!hidden) logLine(QStringLiteral("session"), QStringLiteral("tx"), QStringLiteral("> ") + line);
}

void AppController::sendControl(const QString &name)
{
    if (!m_session || !m_session->isActive()) return;
    static const QHash<QString, QByteArray> keys = {
        {QStringLiteral("ctrl-c"), QByteArray("\x03")}, {QStringLiteral("ctrl-d"), QByteArray("\x04")},
        {QStringLiteral("ctrl-z"), QByteArray("\x1a")}, {QStringLiteral("ctrl-l"), QByteArray("\x0c")},
        {QStringLiteral("ctrl-u"), QByteArray("\x15")}, {QStringLiteral("esc"), QByteArray("\x1b")},
        {QStringLiteral("tab"), QByteArray("\t")}, {QStringLiteral("enter"), QByteArray("\r")},
        {QStringLiteral("q"), QByteArray("q")}, {QStringLiteral("space"), QByteArray(" ")}};
    if (keys.contains(name)) m_session->sendNow(keys.value(name));
}

void AppController::answerHostKey(int answer)
{
    if (m_session) m_session->answerHostKey(answer);
    if (answer == SshWorker::AcceptSave) emit keysChanged();
}

void AppController::disconnectSession()
{
    if (m_session) m_session->disconnectSession();
}

void AppController::abortSession()
{
    if (m_session) m_session->abort();
}

void AppController::clearTerminal()
{
    m_term->feed("\x1b[H\x1b[2J\x1b[3J");
    m_term->clearScrollback();
}

void AppController::checkPasswordPrompt()
{
    bool prompt = false;
    if (m_session && m_session->isActive() && m_lineMode) {
        const QString line = m_term->lineText(m_term->scrollbackSize() + m_term->cursorY()).trimmed().toLower();
        prompt = line.endsWith(QLatin1String("password:")) || line.endsWith(QLatin1String("passphrase:"))
                 || line.endsWith(QLatin1String("mot de passe :")) || line.endsWith(QLatin1String("mot de passe:"))
                 || (line.contains(QLatin1String("password for")) && line.endsWith(QLatin1Char(':')));
    }
    if (prompt != m_passwordPrompt) {
        m_passwordPrompt = prompt;
        emit passwordPromptChanged();
    }
}

// ==== Server ===============================================================================================

#ifdef RADIOSSH_HAS_SERVER

void AppController::applyServerConfig()
{
    m_server->configure(m_settings.server, myCall(), m_settings.radio.modem.channel);
    emit serverChanged();
    emit accountsChanged();
}

QString AppController::startServer()
{
    QString error;
    applyServerConfig();
    if (!m_server->start(&error)) return error;
    if (!m_settings.server.enabled) {
        m_settings.server.enabled = true;
        m_settings.save();
        emit configChanged();
    }
    if (!m_engine->isRunning()) {
        logLine(QStringLiteral("server"), QStringLiteral("warn"),
                tr("The server waits for the modem: it answers calls once the modem runs"));
    }
    emit serverChanged();
    emit accountsChanged();
    return QString();
}

void AppController::stopServer()
{
    m_server->stop();
    m_settings.server.enabled = false;
    m_settings.save();
    emit configChanged();
    emit serverChanged();
}

void AppController::kickSession(int index)
{
    const auto list = m_server->sessions();
    if (index >= 0 && index < list.size()) list.at(index)->kick(tr("Disconnected by the server operator"));
}

bool AppController::serverRunning() const { return m_server && m_server->isRunning(); }
QString AppController::serverCallsign() const { return m_settings.server.effectiveCallsign(myCall()); }

QString AppController::serverFingerprint() const
{
    if (!m_server) return QString();
    if (!m_server->hostKey().isValid()) const_cast<RadioServer *>(m_server)->loadHostKey();
    return m_server->hostFingerprint();
}

QString AppController::serverTcp() const { return m_server ? m_server->tcpDescription() : QString(); }
QVariantList AppController::serverSessions() const { return m_server ? m_server->sessionInfo() : QVariantList(); }

QVariantList AppController::accounts() const
{
    AccountStore store;
    store.load();
    QVariantList out;
    for (const Account &a : store.accounts()) out << account(a.name);
    return out;
}

QVariantMap AppController::account(const QString &name) const
{
    AccountStore store;
    store.load();
    const Account *a = store.find(name);
    if (!a) return QVariantMap();
    QVariantList keys;
    for (const QString &k : a->keys) {
        QByteArray pub;
        QString comment;
        crypto::parsePublicKeyLine(k, &pub, &comment);
        keys << QVariantMap{{QStringLiteral("line"), k}, {QStringLiteral("fingerprint"), crypto::fingerprint(pub)},
                            {QStringLiteral("comment"), comment}};
    }
    return {{QStringLiteral("name"), a->name},
            {QStringLiteral("enabled"), a->enabled},
            {QStringLiteral("callsigns"), a->callsigns.join(QStringLiteral(", "))},
            {QStringLiteral("hasPassword"), a->hasPassword()},
            {QStringLiteral("keys"), keys},
            {QStringLiteral("systemUser"), a->systemUser},
            {QStringLiteral("shell"), a->shell},
            {QStringLiteral("workingDirectory"), a->workingDirectory}};
}

QString AppController::writeAccounts(const std::function<bool(QString *)> &change)
{
    AccountStore &store = m_server->accounts();
    QString error;
    if (!store.load(&error)) return error;
    if (!change(&error)) return error;
    if (!store.save(&error)) return tr("Cannot save the accounts: %1").arg(error);
    emit accountsChanged();
    return QString();
}

QString AppController::saveAccount(const QVariantMap &m)
{
    const QString name = m.value(QStringLiteral("name")).toString().trimmed();
    if (!AccountStore::isValidName(name)) return tr("Account names use letters, digits, dot, dash and underscore (32 at most).");
    return writeAccounts([&](QString *) {
        Account a;
        if (const Account *old = m_server->accounts().find(name)) a = *old;
        a.name = name;
        a.enabled = m.value(QStringLiteral("enabled"), true).toBool();
        a.callsigns.clear();
        for (const QString &c : m.value(QStringLiteral("callsigns")).toString().split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts))
            a.callsigns << c.trimmed().toUpper();
        a.systemUser = m.value(QStringLiteral("systemUser")).toString().trimmed();
        a.shell = m.value(QStringLiteral("shell")).toString().trimmed();
        a.workingDirectory = m.value(QStringLiteral("workingDirectory")).toString().trimmed();
        m_server->accounts().upsert(a);
        return true;
    });
}

QString AppController::deleteAccount(const QString &name)
{
    return writeAccounts([&](QString *e) {
        if (m_server->accounts().remove(name)) return true;
        *e = tr("No account named %1").arg(name);
        return false;
    });
}

QString AppController::setAccountPassword(const QString &name, const QString &password)
{
    if (password.size() < 8) return tr("Use at least 8 characters.");
    return writeAccounts([&](QString *e) {
        if (m_server->accounts().setPassword(name, password)) return true;
        *e = tr("No account named %1").arg(name);
        return false;
    });
}

QString AppController::clearAccountPassword(const QString &name)
{
    return writeAccounts([&](QString *) { return m_server->accounts().clearPassword(name); });
}

QString AppController::addAccountKey(const QString &name, const QString &line)
{
    return writeAccounts([&](QString *e) { return m_server->accounts().addKey(name, line.trimmed(), e); });
}

QString AppController::removeAccountKey(const QString &name, int index)
{
    return writeAccounts([&](QString *) { return m_server->accounts().removeKey(name, index); });
}

#else   // no server on this platform

void AppController::applyServerConfig() {}
QString AppController::startServer() { return tr("No server on this platform"); }
void AppController::stopServer() {}
void AppController::kickSession(int) {}
bool AppController::serverRunning() const { return false; }
QString AppController::serverCallsign() const { return QString(); }
QString AppController::serverFingerprint() const { return QString(); }
QString AppController::serverTcp() const { return QString(); }
QVariantList AppController::serverSessions() const { return {}; }
QVariantList AppController::accounts() const { return {}; }
QVariantMap AppController::account(const QString &) const { return {}; }
QString AppController::writeAccounts(const std::function<bool(QString *)> &) { return tr("No server on this platform"); }
QString AppController::saveAccount(const QVariantMap &) { return tr("No server on this platform"); }
QString AppController::deleteAccount(const QString &) { return tr("No server on this platform"); }
QString AppController::setAccountPassword(const QString &, const QString &) { return tr("No server on this platform"); }
QString AppController::clearAccountPassword(const QString &) { return tr("No server on this platform"); }
QString AppController::addAccountKey(const QString &, const QString &) { return tr("No server on this platform"); }
QString AppController::removeAccountKey(const QString &, int) { return tr("No server on this platform"); }

#endif

// ==== Keys ===================================================================================================

QString AppController::clientPublicKey() const
{
    return m_key.isValid() ? crypto::publicKeyLine(m_key.publicKey, QStringLiteral("%1@radiossh").arg(myCall())) : QString();
}

QString AppController::clientFingerprint() const
{
    return m_key.isValid() ? crypto::fingerprint(m_key.publicKey) : QString();
}

QVariantList AppController::knownServers() const
{
    QVariantList out;
    KnownServers known(Settings::knownServersPath());
    for (const auto &e : known.entries()) {
        out << QVariantMap{{QStringLiteral("identity"), e.first}, {QStringLiteral("fingerprint"), crypto::fingerprint(e.second)}};
    }
    return out;
}

QString AppController::sshKeyPath() const
{
    return QDir::toNativeSeparators(QDir(RadioConfig::configDir()).filePath(QStringLiteral("ssh_id_ed25519")));
}

QString AppController::sshPublicKey() const
{
    QFile f(sshKeyPath() + QStringLiteral(".pub"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return QString();
    return QString::fromUtf8(f.readAll()).trimmed();
}

QString AppController::regenerateClientKey()
{
    const crypto::KeyPair k = crypto::generateKeyPair();
    QString error;
    if (!crypto::saveKeyPair(Settings::clientKeyPath(), k, QStringLiteral("%1 RadioSSH").arg(myCall()), &error))
        return error;
    m_key = k;
    emit keysChanged();
    logLine(QStringLiteral("session"), QStringLiteral("warn"), tr("New station key %1").arg(clientFingerprint()));
    return QString();
}

QString AppController::removeKnownServer(const QString &identity)
{
    KnownServers known(Settings::knownServersPath());
    QString error;
    if (!known.remove(identity, &error)) return error;
    emit keysChanged();
    return QString();
}

QString AppController::generateSshKey()
{
    QString error;
    const QString line = SshWorker::generateKey(QDir::fromNativeSeparators(sshKeyPath()), &error);
    if (line.isEmpty()) return error;
    emit keysChanged();
    return QString();
}

void AppController::copyText(const QString &text)
{
    QGuiApplication::clipboard()->setText(text);
}

QString AppController::clipboardText() const
{
    return QGuiApplication::clipboard()->text();
}

// ==== Devices ===============================================================================================

QVariantList AppController::audioInputs() const
{
    QVariantList out;
    for (const AudioDevice &d : audiodevices::inputs())
        out << QVariantMap{{QStringLiteral("value"), d.value}, {QStringLiteral("label"), d.label}};
    return out;
}

QVariantList AppController::audioOutputs() const
{
    QVariantList out;
    for (const AudioDevice &d : audiodevices::outputs())
        out << QVariantMap{{QStringLiteral("value"), d.value}, {QStringLiteral("label"), d.label}};
    return out;
}

QStringList AppController::serialPorts() const
{
    QStringList out;
#if defined(Q_OS_WIN)
    QSettings reg(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DEVICEMAP\\SERIALCOMM"), QSettings::NativeFormat);
    for (const QString &k : reg.allKeys()) out << reg.value(k).toString();
#elif defined(Q_OS_ANDROID)
    out = androidptt::devices();
#else
    const QDir dev(QStringLiteral("/dev"));
    for (const QString &n : dev.entryList({QStringLiteral("ttyUSB*"), QStringLiteral("ttyACM*"), QStringLiteral("ttyS0"),
                                           QStringLiteral("ttyAMA*")}, QDir::System))
        out << dev.filePath(n);
    const QDir byId(QStringLiteral("/dev/serial/by-id"));
    for (const QString &n : byId.entryList(QDir::System | QDir::Files)) out << byId.filePath(n);
#endif
    out.sort();
    return out;
}

QString AppController::urlToPath(const QString &url) const
{
    const QUrl u(url);
    return QDir::toNativeSeparators(u.isLocalFile() ? u.toLocalFile() : url);
}
