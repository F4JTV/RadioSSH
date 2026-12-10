/*
 * tst_ssh.cpp - the SSH mode end to end: libssh in the client, the bridge,
 * the RSH/1 relay of the server, a real sshd.
 *
 * Needs an sshd to talk to, given as
 *   RADIOSSH_TEST_SSHD=host:port:user:password
 * and is skipped otherwise.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ClientSession.h"
#include "LoopbackTransport.h"
#include "RadioServer.h"
#include "Settings.h"
#include "SshWorker.h"

#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

class TestSsh : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    RadioServer *m_server = nullptr;
    QStringList m_sshd;

    struct Client
    {
        ClientSession *session = nullptr;
        QByteArray output;
        QString endReason;
        bool ended = false;
        int questions = 0;
    };

    void connectClient(Client &c)
    {
        ClientSession::Params p;
        p.profile.transport = QStringLiteral("radio");
        p.profile.server = QStringLiteral("F4SRV-10");
        p.profile.mode = QStringLiteral("ssh");
        p.profile.sshUser = m_sshd.at(2);
        p.profile.sshAuth = QStringLiteral("password");
        p.profile.lineMode = false;
        p.myCall = QStringLiteral("F4CLI-1");
        p.password = m_sshd.at(3);
        p.sshKnownHostsPath = m_dir.filePath(QStringLiteral("ssh_known_hosts"));
        p.keyBatchMs = 10;
        auto [clientEnd, serverEnd] = LoopbackTransport::pair(p.myCall, p.profile.server);
        m_server->accept(serverEnd);
        c.session = new ClientSession(clientEnd, p, this);
        connect(c.session, &ClientSession::output, this, [&c](const QByteArray &d) { c.output += d; });
        connect(c.session, &ClientSession::ended, this, [&c](const QString &r) { c.ended = true; c.endReason = r; });
        connect(c.session, &ClientSession::hostKeyQuestion, this,
                [&c](const QString &, const QString &, const QString &, bool, bool ssh) {
                    QVERIFY(ssh);
                    ++c.questions;
                    QTimer::singleShot(0, c.session, [&c] { c.session->answerHostKey(SshWorker::AcceptSave); });
                });
    }

private slots:
    void initTestCase()
    {
        const QString env = qEnvironmentVariable("RADIOSSH_TEST_SSHD");
        m_sshd = env.split(QLatin1Char(':'));
        if (m_sshd.size() != 4) QSKIP("RADIOSSH_TEST_SSHD=host:port:user:password not set");
        if (!SshWorker::available()) QSKIP("built without libssh");
        SshWorker::globalInit();
        QStandardPaths::setTestModeEnabled(true);
        ServerConfig cfg;
        cfg.callsign = QStringLiteral("F4SRV-10");
        cfg.allowShell = false;
        cfg.allowSsh = true;
        cfg.sshHost = m_sshd.at(0);
        cfg.sshPort = m_sshd.at(1).toInt();
        cfg.sshCallsigns = {QStringLiteral("F4CLI-*")};
        cfg.outputDelayMs = 10;
        m_server = new RadioServer(nullptr, this);
        m_server->configure(cfg, QStringLiteral("F4SRV"), 0);
        QString error;
        QVERIFY2(m_server->start(&error), qPrintable(error));
        qInfo("libssh %s", qPrintable(SshWorker::libraryVersion()));
    }

    void passwordSession()
    {
        Client c;
        connectClient(c);
        QTRY_VERIFY_WITH_TIMEOUT(c.session->state() == ClientSession::State::Ssh || c.ended, 30000);
        QVERIFY2(!c.ended, qPrintable(c.endReason));
        QCOMPARE(c.questions, 1);
        c.session->sendNow("echo ssh-$((20+3))\r");
        QTRY_VERIFY_WITH_TIMEOUT(c.output.contains("ssh-23"), 10000);
        c.session->sendNow("exit\r");
        QTRY_VERIFY_WITH_TIMEOUT(c.ended, 10000);
        // The wire carried the SSH stream, not the text.
        QVERIFY(c.session->wireIn() > 1000);
    }

    void knownHostRemembered()
    {
        Client c;
        connectClient(c);
        QTRY_VERIFY_WITH_TIMEOUT(c.session->state() == ClientSession::State::Ssh || c.ended, 30000);
        QVERIFY2(!c.ended, qPrintable(c.endReason));
        QCOMPARE(c.questions, 0);
        c.session->disconnectSession();
        QTRY_VERIFY_WITH_TIMEOUT(c.ended, 10000);
    }

    void relayRefusedForOthers()
    {
        // A callsign outside the relay list is turned away before any SSH.
        ClientSession::Params p;
        p.profile.transport = QStringLiteral("radio");
        p.profile.server = QStringLiteral("F4SRV-10");
        p.profile.mode = QStringLiteral("ssh");
        p.profile.sshUser = m_sshd.at(2);
        p.myCall = QStringLiteral("F9BAD");
        p.sshKnownHostsPath = m_dir.filePath(QStringLiteral("ssh_known_hosts"));
        auto [clientEnd, serverEnd] = LoopbackTransport::pair(p.myCall, p.profile.server);
        m_server->accept(serverEnd);
        Client c;
        c.session = new ClientSession(clientEnd, p, this);
        connect(c.session, &ClientSession::ended, this, [&c](const QString &r) { c.ended = true; c.endReason = r; });
        QTRY_VERIFY(c.ended);
        QVERIFY2(c.endReason.contains(QStringLiteral("may not use the SSH relay")), qPrintable(c.endReason));
    }

    void cleanupTestCase()
    {
        if (m_server) m_server->stop();
    }
};

QTEST_GUILESS_MAIN(TestSsh)
#include "tst_ssh.moc"
