/*
 * tst_session.cpp - client and server sessions end to end, with a real
 * shell behind a pseudo terminal, over an in-memory link and over TCP.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AccountStore.h"
#include "ClientSession.h"
#include "KnownServers.h"
#include "LoopbackTransport.h"
#include "RadioServer.h"
#include "Settings.h"
#include "SshWorker.h"
#include "TcpTransport.h"

#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <unistd.h>

namespace {
const QString ServerCall = QStringLiteral("F4SRV-10");
const QString ClientCall = QStringLiteral("F4CLI-1");
const QString Password = QStringLiteral("radio-secret-73");
} // namespace

class TestSession : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    RadioServer *m_server = nullptr;
    crypto::KeyPair m_key;

    struct Client
    {
        ClientSession *session = nullptr;
        QByteArray output;
        QString endReason;
        bool ended = false;
        int questions = 0;
        bool changedKey = false;
    };

    static bool prompt(const QByteArray &out) { return out.contains("$ ") || out.contains("# "); }

    ClientSession::Params params(const QString &auth, bool lineMode, const QString &myCall = ClientCall)
    {
        ClientSession::Params p;
        p.profile.transport = QStringLiteral("radio");
        p.profile.server = ServerCall;
        p.profile.user = QStringLiteral("test");
        p.profile.auth = auth;
        p.profile.lineMode = lineMode;
        p.profile.compression = true;
        p.myCall = myCall;
        p.key = m_key;
        p.password = Password;
        p.knownServersPath = m_dir.filePath(QStringLiteral("known_servers"));
        p.keyBatchMs = 20;
        return p;
    }

    // Wires a client session; host keys are accepted and remembered unless
    // reject is set.
    void wire(Client &c, int answer = SshWorker::AcceptSave)
    {
        connect(c.session, &ClientSession::output, this, [&c](const QByteArray &d) { c.output += d; });
        connect(c.session, &ClientSession::ended, this, [&c](const QString &r) { c.ended = true; c.endReason = r; });
        connect(c.session, &ClientSession::hostKeyQuestion, this,
                [&c, answer](const QString &, const QString &, const QString &, bool changed, bool) {
                    ++c.questions;
                    c.changedKey = changed;
                    QTimer::singleShot(0, c.session, [&c, answer] { c.session->answerHostKey(answer); });
                });
    }

    void connectLoopback(Client &c, const ClientSession::Params &p, int answer = SshWorker::AcceptSave)
    {
        auto [clientEnd, serverEnd] = LoopbackTransport::pair(p.myCall, ServerCall);
        m_server->accept(serverEnd);
        c.session = new ClientSession(clientEnd, p, this);
        wire(c, answer);
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(m_dir.isValid());
        // A clean settings folder for the server (host key, accounts).
        QDir(RadioConfig::configDir()).removeRecursively();

        m_key = crypto::generateKeyPair();
        AccountStore store;
        Account a;
        a.name = QStringLiteral("test");
        a.callsigns = {QStringLiteral("F4CLI-*")};
        a.shell = QStringLiteral("/bin/sh");
        // Run as root (a container), the server wants the system user said.
        if (::geteuid() == 0) a.systemUser = QStringLiteral("root");
        a.workingDirectory = m_dir.path();
        a.keys << crypto::publicKeyLine(m_key.publicKey, QStringLiteral("test"));
        store.upsert(a);
        QVERIFY(store.setPassword(QStringLiteral("test"), Password));
        QVERIFY(store.save());

        ServerConfig cfg;
        cfg.enabled = true;
        cfg.callsign = ServerCall;
        cfg.tcpEnabled = true;
        cfg.tcpAddress = QStringLiteral("127.0.0.1");
        cfg.tcpPort = 0;
        cfg.outputDelayMs = 30;
        cfg.banner = QStringLiteral("Hello %PEER%");
        m_server = new RadioServer(nullptr, this);
        if (qEnvironmentVariableIsSet("RADIOSSH_TEST_LOG"))
            connect(m_server, &RadioServer::logMessage, this, [](const QString &l) { qInfo().noquote() << "server:" << l; });
        m_server->configure(cfg, QStringLiteral("F4SRV"), 0);
        QString error;
        QVERIFY2(m_server->start(&error), qPrintable(error));
    }

    void keyLoginLineMode()
    {
        Client c;
        connectLoopback(c, params(QStringLiteral("key"), true));
        QTRY_COMPARE(c.session->state(), ClientSession::State::Shell);
        QCOMPARE(c.questions, 1);
        QVERIFY(c.session->compressionActive());
        QTRY_VERIFY(c.output.contains("Hello F4CLI-1"));
        QTRY_VERIFY(prompt(c.output));                     // the prompt of /bin/sh

        c.session->sendLine(QStringLiteral("echo hello-$((40+2))"), true);
        QTRY_VERIFY(c.output.contains("hello-42"));
        // Once from the local echo; the server removed the shell's echo.
        QCOMPARE(c.output.count("$((40+2))"), 1);

        c.session->sendLine(QStringLiteral("exit"), true);
        QTRY_VERIFY(c.ended);
        QVERIFY2(c.endReason.contains(QStringLiteral("exit code 0")), qPrintable(c.endReason));
        QTRY_COMPARE(m_server->sessions().size(), 0);
    }

    void knownKeyAndFullMode()
    {
        Client c;
        connectLoopback(c, params(QStringLiteral("key"), false));
        QTRY_COMPARE(c.session->state(), ClientSession::State::Shell);
        QCOMPARE(c.questions, 0);                          // remembered last time
        QTRY_VERIFY(prompt(c.output));
        c.session->resize(100, 30);
        QTest::qWait(900);                                 // the resize is debounced
        c.session->sendNow("stty size\r");
        QTRY_VERIFY(c.output.contains("30 100"));
        c.session->disconnectSession();
        QTRY_VERIFY(c.ended);
    }

    void passwordLogin()
    {
        Client c;
        connectLoopback(c, params(QStringLiteral("password"), true));
        QTRY_COMPARE(c.session->state(), ClientSession::State::Shell);
        c.session->sendLine(QStringLiteral("echo $RADIOSSH_CALLSIGN"), true);
        QTRY_VERIFY(c.output.contains("F4CLI-1\r\n"));
        c.session->disconnectSession();
        QTRY_VERIFY(c.ended);
    }

    void wrongPassword()
    {
        ClientSession::Params p = params(QStringLiteral("password"), true);
        p.password = QStringLiteral("not it");
        Client c;
        connectLoopback(c, p);
        QTRY_VERIFY(c.ended);
        QVERIFY2(c.endReason.contains(QStringLiteral("refused")), qPrintable(c.endReason));
    }

    void callsignNotAllowed()
    {
        Client c;
        connectLoopback(c, params(QStringLiteral("key"), true, QStringLiteral("F9BAD")));
        QTRY_VERIFY(c.ended);
        QVERIFY2(c.endReason.contains(QStringLiteral("refused")), qPrintable(c.endReason));
    }

    void changedHostKey()
    {
        KnownServers known(m_dir.filePath(QStringLiteral("known_servers")));
        QVERIFY(known.add(ServerCall, crypto::generateKeyPair().publicKey));
        Client c;
        connectLoopback(c, params(QStringLiteral("key"), true), SshWorker::Reject);
        QTRY_VERIFY(c.ended);
        QCOMPARE(c.questions, 1);
        QVERIFY(c.changedKey);
        QVERIFY(!c.output.contains("Hello"));
        // Put the right key back for the next tests.
        QVERIFY(known.add(ServerCall, m_server->hostKey().publicKey));
    }

    void overTcp()
    {
        const QString desc = m_server->tcpDescription();
        const quint16 port = quint16(desc.section(QLatin1Char(':'), -1).toInt());
        QVERIFY(port > 0);
        ClientSession::Params p = params(QStringLiteral("key"), true);
        p.profile.transport = QStringLiteral("tcp");
        p.profile.host = QStringLiteral("127.0.0.1");
        p.profile.port = port;
        Client c;
        c.session = new ClientSession(new TcpTransport(p.profile.host, port), p, this);
        wire(c);
        QTRY_COMPARE(c.session->state(), ClientSession::State::Shell);
        c.session->sendLine(QStringLiteral("echo tcp-ok"), true);
        QTRY_VERIFY(c.output.contains("tcp-ok\r\n"));
        c.session->disconnectSession();
        QTRY_VERIFY(c.ended);
    }

    void strayTerminal()
    {
        // An operator with an ordinary packet terminal types a line.
        auto [clientEnd, serverEnd] = LoopbackTransport::pair(QStringLiteral("F1XYZ"), ServerCall, this);
        QByteArray got;
        connect(clientEnd, &Transport::received, this, [&got](const QByteArray &d) { got += d; });
        QSignalSpy closed(clientEnd, &Transport::closed);
        m_server->accept(serverEnd);
        clientEnd->send("hello?\r");
        QTRY_VERIFY(got.contains("RadioSSH server"));
        QTRY_COMPARE(closed.count(), 1);
    }

    void cleanupTestCase()
    {
        m_server->stop();
    }
};

QTEST_GUILESS_MAIN(TestSession)
#include "tst_session.moc"
