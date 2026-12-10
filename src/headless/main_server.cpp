/*
 * main_server.cpp - radiossh-server, the server without a window.
 *
 * For a station at a high point or a Raspberry Pi in a cupboard: the same
 * server as in the application, the same config.json and accounts.json,
 * driven from the command line and run by systemd (packaging/systemd).
 * Accounts are managed here too, so a headless machine needs nothing else.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AccountStore.h"
#include "Ax25Link.h"
#include "Callsign.h"
#include "Crypto.h"
#include "DirewolfEngine.h"
#include "ModemRuntime.h"
#include "RadioServer.h"
#include "Settings.h"
#include "SshWorker.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QTextStream>
#include <QTimer>
#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <QSocketNotifier>
#include <csignal>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

QTextStream &err()
{
    static QTextStream s(stderr);
    return s;
}

void logLine(const QString &line)
{
    out() << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) << "  " << line << Qt::endl;
}

// A line typed without echo, for passwords.
QString readSecret(const QString &prompt)
{
    err() << prompt << Qt::flush;
#ifdef Q_OS_WIN
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(h, &mode);
    SetConsoleMode(h, mode & ~DWORD(ENABLE_ECHO_INPUT));
#else
    termios old{}, quiet{};
    const bool tty = isatty(STDIN_FILENO);
    if (tty) {
        tcgetattr(STDIN_FILENO, &old);
        quiet = old;
        quiet.c_lflag &= ~tcflag_t(ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &quiet);
    }
#endif
    QTextStream in(stdin);
    const QString line = in.readLine();
#ifdef Q_OS_WIN
    SetConsoleMode(h, mode);
#else
    if (tty) tcsetattr(STDIN_FILENO, TCSANOW, &old);
#endif
    err() << Qt::endl;
    return line;
}

#ifndef Q_OS_WIN
int g_signalPipe[2] = {-1, -1};
void onSignal(int)
{
    const char c = 1;
    (void)::write(g_signalPipe[1], &c, 1);
}
#else
BOOL WINAPI onConsoleCtrl(DWORD)
{
    QMetaObject::invokeMethod(QCoreApplication::instance(), &QCoreApplication::quit, Qt::QueuedConnection);
    return TRUE;
}
#endif

void installQuitHandlers(QCoreApplication &app)
{
#ifndef Q_OS_WIN
    if (::pipe(g_signalPipe) == 0) {
        auto *n = new QSocketNotifier(g_signalPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(n, &QSocketNotifier::activated, &app, [] {
            char c;
            (void)::read(g_signalPipe[0], &c, 1);
            QCoreApplication::quit();
        });
        struct sigaction sa{};
        sa.sa_handler = onSignal;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGINT, &sa, nullptr);
        sigaction(SIGTERM, &sa, nullptr);
        sigaction(SIGHUP, &sa, nullptr);
    }
    ::signal(SIGPIPE, SIG_IGN);
#else
    SetConsoleCtrlHandler(onConsoleCtrl, TRUE);
#endif
    Q_UNUSED(app);
}

int accountCommand(const QCommandLineParser &p, const QString &accountsPath)
{
    AccountStore store(accountsPath);
    QString error;
    if (!store.load(&error)) {
        err() << "Cannot read " << store.path() << ": " << error << Qt::endl;
        return 1;
    }
    auto save = [&store]() -> int {
        QString e;
        if (!store.save(&e)) {
            err() << "Cannot write " << store.path() << ": " << e << Qt::endl;
            return 1;
        }
        return 0;
    };

    if (p.isSet(QStringLiteral("list-users"))) {
        const auto list = store.accounts();
        if (list.isEmpty()) out() << "No account in " << store.path() << Qt::endl;
        for (const Account &a : list) {
            out() << a.name << (a.enabled ? "" : " (disabled)") << Qt::endl
                  << "    callsigns:   " << (a.callsigns.isEmpty() ? QStringLiteral("(none: nobody can log in)") : a.callsigns.join(QStringLiteral(", "))) << Qt::endl
                  << "    password:    " << (a.hasPassword() ? "set" : "none") << Qt::endl
                  << "    keys:        " << a.keys.size() << Qt::endl;
            for (const QString &k : a.keys) {
                QByteArray pub;
                QString comment;
                crypto::parsePublicKeyLine(k, &pub, &comment);
                out() << "        " << crypto::fingerprint(pub) << "  " << comment << Qt::endl;
            }
            if (!a.systemUser.isEmpty()) out() << "    system user: " << a.systemUser << Qt::endl;
            if (!a.shell.isEmpty()) out() << "    shell:       " << a.shell << Qt::endl;
        }
        return 0;
    }

    if (p.isSet(QStringLiteral("add-user"))) {
        const QString name = p.value(QStringLiteral("add-user"));
        if (!AccountStore::isValidName(name)) {
            err() << "Invalid name: letters, digits, . _ - (32 at most)" << Qt::endl;
            return 1;
        }
        Account a;
        if (const Account *existing = store.find(name)) a = *existing;
        a.name = name;
        if (p.isSet(QStringLiteral("callsigns"))) {
            a.callsigns.clear();
            for (const QString &c : p.value(QStringLiteral("callsigns")).split(QLatin1Char(','), Qt::SkipEmptyParts))
                a.callsigns << c.trimmed().toUpper();
        }
        if (p.isSet(QStringLiteral("system-user"))) a.systemUser = p.value(QStringLiteral("system-user"));
        if (p.isSet(QStringLiteral("shell"))) a.shell = p.value(QStringLiteral("shell"));
        store.upsert(a);
        if (save()) return 1;
        out() << "Account " << name << " saved in " << store.path() << Qt::endl;
        if (a.callsigns.isEmpty()) out() << "Note: no callsign allowed yet (--callsigns F4ABC-*,F4DEF)." << Qt::endl;
        if (!a.hasPassword() && a.keys.isEmpty()) out() << "Note: set a password (--passwd) or add a key (--add-key)." << Qt::endl;
        return 0;
    }

    if (p.isSet(QStringLiteral("passwd"))) {
        const QString name = p.value(QStringLiteral("passwd"));
        if (!store.contains(name)) {
            err() << "No account named " << name << Qt::endl;
            return 1;
        }
        const QString a = readSecret(QStringLiteral("New password for %1: ").arg(name));
        const QString b = readSecret(QStringLiteral("Again: "));
        if (a != b) {
            err() << "The two entries differ." << Qt::endl;
            return 1;
        }
        if (a.size() < 8) {
            err() << "At least 8 characters." << Qt::endl;
            return 1;
        }
        store.setPassword(name, a);
        if (save()) return 1;
        out() << "Password set for " << name << Qt::endl;
        return 0;
    }

    if (p.isSet(QStringLiteral("add-key"))) {
        const QStringList args = p.positionalArguments();
        const QString name = p.value(QStringLiteral("add-key"));
        const QString line = args.join(QLatin1Char(' '));
        if (!store.addKey(name, line, &error)) {
            err() << error << Qt::endl;
            return 1;
        }
        if (save()) return 1;
        QByteArray pub;
        crypto::parsePublicKeyLine(line, &pub);
        out() << "Key " << crypto::fingerprint(pub) << " added to " << name << Qt::endl;
        return 0;
    }

    if (p.isSet(QStringLiteral("del-user"))) {
        const QString name = p.value(QStringLiteral("del-user"));
        if (!store.remove(name)) {
            err() << "No account named " << name << Qt::endl;
            return 1;
        }
        if (save()) return 1;
        out() << "Account " << name << " removed" << Qt::endl;
        return 0;
    }
    return -1;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("RadioSSH"));
    app.setApplicationVersion(QStringLiteral(RADIOSSH_VERSION));

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral(
        "RadioSSH server: remote shell over AX.25 packet radio (embedded Dire Wolf modem).\n"
        "Settings: config.json in %1").arg(RadioConfig::configDir()));
    p.addHelpOption();
    p.addVersionOption();
    p.addOption({QStringLiteral("config"), QStringLiteral("Settings file (default: config.json in the settings folder)."), QStringLiteral("path")});
    p.addOption({QStringLiteral("modem-conf"), QStringLiteral("Start the modem with this direwolf.conf."), QStringLiteral("path")});
    p.addOption({QStringLiteral("no-modem"), QStringLiteral("Do not start the modem (TCP only).")});
    p.addOption({QStringLiteral("callsign"), QStringLiteral("Server callsign, e.g. F4ABC-10."), QStringLiteral("call")});
    p.addOption({QStringLiteral("tcp"), QStringLiteral("Also listen on TCP, [address:]port."), QStringLiteral("addr")});
    p.addOption({QStringLiteral("init"), QStringLiteral("Write a starting config.json (server on) and exit.")});
    p.addOption({QStringLiteral("show-hostkey"), QStringLiteral("Print the host key fingerprint and exit.")});
    p.addOption({QStringLiteral("list-users"), QStringLiteral("List the accounts and exit.")});
    p.addOption({QStringLiteral("add-user"), QStringLiteral("Create or update an account and exit."), QStringLiteral("name")});
    p.addOption({QStringLiteral("callsigns"), QStringLiteral("With --add-user: allowed callsigns, comma separated (F4ABC-* for any SSID)."), QStringLiteral("list")});
    p.addOption({QStringLiteral("system-user"), QStringLiteral("With --add-user: system user the shell runs as (server run as root)."), QStringLiteral("user")});
    p.addOption({QStringLiteral("shell"), QStringLiteral("With --add-user: shell program for this account."), QStringLiteral("program")});
    p.addOption({QStringLiteral("passwd"), QStringLiteral("Set the password of an account (asked on the terminal) and exit."), QStringLiteral("name")});
    p.addOption({QStringLiteral("add-key"), QStringLiteral("Add a public key (rsh-ed25519 ..., as arguments) to an account and exit."), QStringLiteral("name")});
    p.addOption({QStringLiteral("del-user"), QStringLiteral("Remove an account and exit."), QStringLiteral("name")});
    p.addPositionalArgument(QStringLiteral("key"), QStringLiteral("With --add-key: the public key line."), QStringLiteral("[key...]"));
    p.process(app);

    const QString configPath = p.isSet(QStringLiteral("config"))
                                   ? QFileInfo(p.value(QStringLiteral("config"))).absoluteFilePath()
                                   : Settings::configPath();

    const int rc = accountCommand(p, AccountStore::defaultPath());
    if (rc >= 0) return rc;

    Settings settings = Settings::load(configPath);

    if (p.isSet(QStringLiteral("init"))) {
        if (QFileInfo::exists(configPath)) {
            err() << configPath << " exists already; edit it, or remove it first." << Qt::endl;
            return 1;
        }
        settings.server.enabled = true;
        if (p.isSet(QStringLiteral("callsign"))) {
            settings.server.callsign = callsign::normalize(p.value(QStringLiteral("callsign")));
            settings.radio.station.callsign = callsign::base(settings.server.callsign);
        }
        QString e;
        if (!settings.save(configPath, &e)) {
            err() << "Cannot write " << configPath << ": " << e << Qt::endl;
            return 1;
        }
        out() << "Wrote " << configPath << Qt::endl
              << "Edit the station callsign, the sound card and the PTT there (\"station\", \"modem\"),"
              << " then add an account: radiossh-server --add-user NAME --callsigns CALL-*" << Qt::endl;
        return 0;
    }

    if (p.isSet(QStringLiteral("callsign"))) settings.server.callsign = callsign::normalize(p.value(QStringLiteral("callsign")));
    if (p.isSet(QStringLiteral("tcp"))) {
        const QString v = p.value(QStringLiteral("tcp"));
        const int colon = v.lastIndexOf(QLatin1Char(':'));
        settings.server.tcpEnabled = true;
        if (colon >= 0) {
            settings.server.tcpAddress = v.left(colon);
            settings.server.tcpPort = v.mid(colon + 1).toInt();
        } else {
            settings.server.tcpPort = v.toInt();
        }
    }

    SshWorker::globalInit();
    modemruntime::prepareDataFolder();

    DirewolfEngine engine;
    Ax25LinkManager links(&engine);
    RadioServer server(&links);
    server.configure(settings.server, settings.radio.myCall(), settings.radio.modem.channel);

    if (p.isSet(QStringLiteral("show-hostkey"))) {
        QString e;
        if (!server.loadHostKey(&e)) {
            err() << e << Qt::endl;
            return 1;
        }
        out() << server.hostFingerprint() << "  (" << Settings::hostKeyPath() << ")" << Qt::endl;
        return 0;
    }

    QObject::connect(&server, &RadioServer::logMessage, &app, logLine);
    QObject::connect(&links, &Ax25LinkManager::logMessage, &app, logLine);
    QObject::connect(&engine, &DirewolfEngine::logMessage, &app, [](DirewolfEngine::LogLevel level, const QString &line) {
        if (level == DirewolfEngine::Error || level == DirewolfEngine::Info) logLine(QStringLiteral("modem: ") + line);
    });

    out() << "RadioSSH server " << RADIOSSH_VERSION << ", Dire Wolf " << DirewolfEngine::direwolfVersion()
          << (SshWorker::available() ? QStringLiteral(", libssh %1").arg(SshWorker::libraryVersion()) : QString())
          << Qt::endl << "Settings: " << configPath << Qt::endl;

    QString error;
    if (!server.start(&error)) {
        err() << "Cannot start the server: " << error << Qt::endl;
        return 1;
    }

    const bool useModem = !p.isSet(QStringLiteral("no-modem"));
    QString modemConf;
    if (useModem) {
        modemConf = p.isSet(QStringLiteral("modem-conf"))
                        ? QFileInfo(p.value(QStringLiteral("modem-conf"))).absoluteFilePath()
                        : modemruntime::configFileFor(settings, &error);
        if (modemConf.isEmpty()) {
            err() << "Modem configuration: " << error << Qt::endl;
            return 1;
        }
        logLine(QStringLiteral("Starting the modem with %1").arg(modemConf));
        QObject::connect(&engine, &DirewolfEngine::startFailed, &app, [](const QString &reason) {
            logLine(QStringLiteral("The modem could not start: %1").arg(reason));
            QCoreApplication::exit(2);
        });
        // A fault (a sound card unplugged, a PTT device gone) stops the
        // core: try again a little later rather than leave the site deaf.
        QObject::connect(&engine, &DirewolfEngine::stopped, &app, [&engine, modemConf](bool afterFault) {
            if (!afterFault) return;
            logLine(QStringLiteral("The modem stopped after a fault; restarting in 15 s"));
            QTimer::singleShot(15000, &engine, [&engine, modemConf] {
                if (engine.state() == DirewolfEngine::State::Stopped) engine.start(modemConf);
            });
        });
        engine.start(modemConf);
    }

    installQuitHandlers(app);
    const int result = app.exec();
    logLine(QStringLiteral("Shutting down"));
    server.stop();
    if (engine.isRunning()) {
        engine.stop();
        QTimer t;
        t.setSingleShot(true);
        t.start(5000);
        while (engine.state() != DirewolfEngine::State::Stopped && t.isActive()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
        }
    }
    SshWorker::globalCleanup();
    return result;
}
