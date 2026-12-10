/*
 * radio_e2e_client.cpp - a scripted client for scripts/run_radio_e2e.sh.
 *
 * Its own embedded modem (on the audio pipes the script sets up), an AX.25
 * call to the radiossh-server running in another process, a key login, a
 * few commands, and the exit.  Prints what came back and the link
 * statistics; exit code 0 when the expected output was seen.
 *
 *   radio_e2e_client <direwolf.conf> <mycall> <server call> <key file> <user> [--ssh]
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Ax25Link.h"
#include "ClientSession.h"
#include "Crypto.h"
#include "DirewolfEngine.h"
#include "SshWorker.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QTimer>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("RadioSSH-e2e"));
    const QStringList a = app.arguments();
    if (a.size() < 6) {
        std::fprintf(stderr, "usage: radio_e2e_client <direwolf.conf> <mycall> <server> <keyfile> <user>\n");
        return 2;
    }
    SshWorker::globalInit();
    QElapsedTimer clock;
    clock.start();
    auto say = [&clock](const QString &s) {
        std::printf("[%6.1f s] %s\n", clock.elapsed() / 1000.0, qPrintable(s));
        std::fflush(stdout);
    };

    DirewolfEngine engine;
    Ax25LinkManager links(&engine);
    QObject::connect(&engine, &DirewolfEngine::logMessage, &app, [&say](DirewolfEngine::LogLevel l, const QString &line) {
        if (l == DirewolfEngine::Error || qEnvironmentVariableIsSet("E2E_VERBOSE")) say(QStringLiteral("modem: ") + line);
    });
    QObject::connect(&links, &Ax25LinkManager::logMessage, &app, say);

    ClientSession::Params p;
    p.profile.transport = QStringLiteral("radio");
    p.profile.server = a.at(3);
    p.profile.user = a.at(5);
    p.profile.auth = QStringLiteral("key");
    p.profile.lineMode = true;
    p.profile.compression = true;
    p.myCall = a.at(2);
    p.key = crypto::loadKeyPair(a.at(4));
    p.knownServersPath = a.at(4) + QStringLiteral(".known");
    p.keyBatchMs = 100;
    if (!p.key.isValid()) {
        say(QStringLiteral("cannot read the key"));
        return 2;
    }

    QByteArray output;
    int result = 1;
    QObject::connect(&engine, &DirewolfEngine::startFailed, &app, [&](const QString &r) {
        say(QStringLiteral("modem failed: ") + r);
        app.exit(2);
    });
    QObject::connect(&engine, &DirewolfEngine::started, &app, [&] {
        say(QStringLiteral("modem up, calling ") + p.profile.server);
        Ax25Transport *t = links.connectTo(0, p.myCall, p.profile.server, QString());
        auto *s = new ClientSession(t, p, &app);
        QObject::connect(s, &ClientSession::status, &app, say);
        QObject::connect(s, &ClientSession::hostKeyQuestion, &app,
                         [s, &say](const QString &id, const QString &fp, const QString &, bool, bool) {
                             say(QStringLiteral("host key of %1: %2 - accepting").arg(id, fp));
                             s->answerHostKey(SshWorker::AcceptSave);
                         });
        QObject::connect(s, &ClientSession::output, &app, [&output](const QByteArray &d) {
            output += d;
            std::fwrite(d.constData(), 1, size_t(d.size()), stdout);
            std::fflush(stdout);
        });
        QObject::connect(s, &ClientSession::stateChanged, &app, [s, &say] {
            if (s->state() != ClientSession::State::Shell) return;
            say(QStringLiteral("shell open, sending commands"));
            s->sendLine(QStringLiteral("echo e2e-$((6*7)); uname -s"), true);
            QTimer::singleShot(100, s, [s] { s->sendLine(QStringLiteral("seq 1 60 | tr '\\n' ' '; echo; echo done-$((3+4))"), true); });
        });
        QObject::connect(s, &ClientSession::stateChanged, &app, [s, &output, &say] {
            Q_UNUSED(output);
            Q_UNUSED(say);
            Q_UNUSED(s);
        });
        auto *poll = new QTimer(&app);
        QObject::connect(poll, &QTimer::timeout, &app, [s, &output, poll] {
            if (output.contains("done-7")) {
                poll->stop();
                s->sendLine(QStringLiteral("exit"), true);
            }
        });
        poll->start(200);
        QObject::connect(s, &ClientSession::ended, &app, [&, s](const QString &why) {
            say(QStringLiteral("ended: ") + why);
            say(QStringLiteral("wire: %1 bytes out, %2 in; raw: %3 out, %4 in")
                    .arg(s->wireOut()).arg(s->wireIn()).arg(s->rawOut()).arg(s->rawIn()));
            const bool ok = output.contains("e2e-42") && output.contains("Linux") && output.contains("60 ")
                            && output.contains("done-7") && why.contains(QStringLiteral("exit code 0"));
            result = ok ? 0 : 1;
            say(ok ? QStringLiteral("E2E OK") : QStringLiteral("E2E FAILED"));
            engine.stop();
        });
    });
    QObject::connect(&engine, &DirewolfEngine::stopped, &app, [&] { app.exit(result); });
    QTimer::singleShot(240000, &app, [&] {
        say(QStringLiteral("timeout"));
        result = 3;
        engine.stop();
    });
    engine.start(a.at(1));
    return app.exec();
}
