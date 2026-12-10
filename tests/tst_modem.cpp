/*
 * tst_modem.cpp - the connected-mode plumbing of the embedded modem.
 *
 * The modem runs on ALSA's null device (silence in, transmit audio thrown
 * away): a call to a station that never answers must go out as SABM
 * frames, be retried, and end with a link_terminated timeout - the whole
 * path from Ax25LinkManager through dw_embed to Dire Wolf's link layer and
 * back.  Skipped when the null device cannot be opened.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Ax25Link.h"
#include "DirewolfEngine.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class TestModem : public QObject
{
    Q_OBJECT

private slots:
    void callNobody()
    {
        QTemporaryDir dir;
        QDir::setCurrent(QStringLiteral(TEST_DW_DATA_DIR "/.."));   // data/tocalls.yaml
        const QString conf = dir.filePath(QStringLiteral("direwolf.conf"));
        QFile f(conf);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("ADEVICE null null\nARATE 44100\nCHANNEL 0\nMYCALL N0CALL\nMODEM 1200\n"
                "TXDELAY 10\nTXTAIL 5\nPERSIST 255\nSLOTTIME 1\n"
                "PACLEN 64\nMAXFRAME 3\nFRACK 1\nRETRY 2\nMAXV22 0\n");
        f.close();

        DirewolfEngine engine;
        Ax25LinkManager links(&engine);
        QStringList xmit;
        connect(&engine, &DirewolfEngine::logMessage, this, [&xmit](DirewolfEngine::LogLevel l, const QString &line) {
            if (l == DirewolfEngine::Xmit || line.contains(QLatin1String("SABM"))) xmit << line;
        });
        QSignalSpy started(&engine, &DirewolfEngine::started);
        QSignalSpy failed(&engine, &DirewolfEngine::startFailed);
        engine.start(conf);
        QTRY_VERIFY_WITH_TIMEOUT(started.count() + failed.count() > 0, 10000);
        if (failed.count()) QSKIP(qPrintable(QStringLiteral("No ALSA null device here: %1").arg(failed.at(0).at(0).toString())));

        QCOMPARE(engine.linkPaclen(), 64);
        QCOMPARE(engine.linkMaxframe(), 3);
        QCOMPARE(links.paclen(), 64);
        QCOMPARE(links.window(), 6);

        links.listen(0, QStringLiteral("N0CALL-10"));
        Ax25Transport *t = links.connectTo(0, QStringLiteral("n0call"), QStringLiteral("N0CALL-7"), QStringLiteral("WIDE1-1"));
        QVERIFY(t);
        QSignalSpy closed(t, &Transport::closed);
        QSignalSpy opened(t, &Transport::opened);
        QTRY_VERIFY_WITH_TIMEOUT(closed.count() == 1, 30000);
        QCOMPARE(opened.count(), 0);
        QVERIFY2(closed.at(0).at(0).toString().contains(QStringLiteral("No answer")), qPrintable(closed.at(0).at(0).toString()));
        // The calls went out: the initial SABM and its retries.
        const QStringList sabm = xmit.filter(QStringLiteral("SABM"));
        QVERIFY2(sabm.size() >= 2, qPrintable(xmit.join(QLatin1Char('\n'))));
        QVERIFY(sabm.first().contains(QStringLiteral("N0CALL>N0CALL-7,WIDE1-1")));

        QSignalSpy stopped(&engine, &DirewolfEngine::stopped);
        engine.stop();
        QTRY_VERIFY_WITH_TIMEOUT(stopped.count() == 1, 10000);
    }
};

QTEST_GUILESS_MAIN(TestModem)
#include "tst_modem.moc"
