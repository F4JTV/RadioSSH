/*
 * tst_protocol.cpp - framing, messages, signatures, password proofs,
 * compression, echo suppression, callsigns.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Callsign.h"
#include "Crypto.h"
#include "LoopbackTransport.h"
#include "RshProtocol.h"
#include "SessionCodec.h"
#include "StreamTools.h"

#include <QSignalSpy>
#include <QTest>

class TestProtocol : public QObject
{
    Q_OBJECT

private slots:
    void framing_data()
    {
        QTest::addColumn<int>("size");
        for (int n : {0, 1, 127, 128, 300, 16383, 16384, 65535}) QTest::newRow(qPrintable(QString::number(n))) << n;
    }

    void framing()
    {
        QFETCH(int, size);
        QByteArray payload(size, '\0');
        for (int i = 0; i < size; ++i) payload[i] = char(i * 7);
        const QByteArray f = rsh::frame(rsh::Data, payload);
        // Fed one byte at a time, as a slow link would.
        rsh::Deframer d;
        quint8 type = 0;
        QByteArray got;
        bool done = false;
        for (int i = 0; i < f.size(); ++i) {
            d.feed(f.mid(i, 1));
            if (d.next(&type, &got)) {
                QCOMPARE(i, f.size() - 1);
                done = true;
            }
        }
        QVERIFY(done);
        QCOMPARE(type, quint8(rsh::Data));
        QCOMPARE(got, payload);
        QVERIFY(!d.failed());
    }

    void framingRejectsHuge()
    {
        rsh::Deframer d;
        d.feed(QByteArray::fromHex("10ffffff07"));
        quint8 t;
        QByteArray p;
        QVERIFY(!d.next(&t, &p));
        QVERIFY(d.failed());
    }

    void messages()
    {
        rsh::HelloMsg h;
        h.mode = rsh::Mode::Ssh;
        h.flags = rsh::HelloCompress | rsh::HelloLineMode;
        h.cols = 132;
        h.rows = 43;
        h.user = QStringLiteral("yoann");
        h.callsign = QStringLiteral("F4ABC-7");
        h.clientNonce = QByteArray(16, 'n');
        h.method = rsh::AuthMethod::Password;
        rsh::HelloMsg h2;
        QVERIFY(rsh::decode(rsh::encode(h), &h2));
        QCOMPARE(h2.mode, rsh::Mode::Ssh);
        QCOMPARE(h2.flags, h.flags);
        QCOMPARE(h2.cols, quint16(132));
        QCOMPARE(h2.rows, quint16(43));
        QCOMPARE(h2.user, h.user);
        QCOMPARE(h2.callsign, h.callsign);
        QCOMPARE(h2.clientNonce, h.clientNonce);
        QCOMPARE(h2.method, rsh::AuthMethod::Password);
        // Not a RadioSSH client: no magic.
        QVERIFY(!rsh::decode(QByteArray("hello world"), &h2));

        rsh::ChallengeMsg c;
        c.serverNonce = QByteArray(16, 's');
        c.salt = QByteArray(16, 'x');
        c.iterations = 20000;
        c.hostKey = QByteArray(32, 'k');
        c.hostSignature = QByteArray(64, 'g');
        c.serverCall = QStringLiteral("F4XYZ-10");
        c.serverName = QStringLiteral("RadioSSH test");
        rsh::ChallengeMsg c2;
        QVERIFY(rsh::decode(rsh::encode(c), &c2));
        QCOMPARE(c2.iterations, quint32(20000));
        QCOMPARE(c2.serverCall, c.serverCall);
        QCOMPARE(c2.hostSignature, c.hostSignature);

        rsh::AuthMsg a;
        a.method = rsh::AuthMethod::Key;
        a.publicKey = QByteArray(32, 'p');
        a.signature = QByteArray(64, 's');
        rsh::AuthMsg a2;
        QVERIFY(rsh::decode(rsh::encode(a), &a2));
        QCOMPARE(a2.publicKey, a.publicKey);
        QCOMPARE(a2.signature, a.signature);

        quint16 cols = 0, rows = 0;
        QVERIFY(rsh::decodeSize(rsh::encodeSize(100, 30), &cols, &rows));
        QCOMPARE(cols, quint16(100));
        QCOMPARE(rows, quint16(30));
        QCOMPARE(rsh::decodeExit(rsh::encodeExit(-3)), -3);
    }

    // RFC 8032, section 7.1, test 1 (empty message) and test 2.
    void ed25519Vectors()
    {
        const crypto::KeyPair k1 = crypto::keyPairFromSeed(
            QByteArray::fromHex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"));
        QCOMPARE(k1.publicKey.toHex(), QByteArray("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"));
        const QByteArray s1 = crypto::sign(k1, QByteArray());
        QCOMPARE(s1.toHex(), QByteArray("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"));
        QVERIFY(crypto::verify(k1.publicKey, QByteArray(), s1));

        const crypto::KeyPair k2 = crypto::keyPairFromSeed(
            QByteArray::fromHex("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"));
        QCOMPARE(k2.publicKey.toHex(), QByteArray("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c"));
        const QByteArray s2 = crypto::sign(k2, QByteArray::fromHex("72"));
        QCOMPARE(s2.toHex(), QByteArray("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"));
        QVERIFY(!crypto::verify(k2.publicKey, QByteArray::fromHex("73"), s2));
    }

    void keyFiles()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("key"));
        QString error;
        const crypto::KeyPair k = crypto::loadOrCreateKeyPair(path, QStringLiteral("test key"), &error);
        QVERIFY2(k.isValid(), qPrintable(error));
#ifndef Q_OS_WIN
        QCOMPARE(QFile::permissions(path) & (QFileDevice::ReadOther | QFileDevice::ReadGroup), QFileDevice::Permissions());
#endif
        QString comment;
        const crypto::KeyPair again = crypto::loadKeyPair(path, &comment);
        QCOMPARE(again.publicKey, k.publicKey);
        QCOMPARE(comment, QStringLiteral("test key"));

        const QString line = crypto::publicKeyLine(k.publicKey, QStringLiteral("F4ABC@shack"));
        QByteArray pub;
        QVERIFY(crypto::parsePublicKeyLine(line, &pub, &comment));
        QCOMPARE(pub, k.publicKey);
        QCOMPARE(comment, QStringLiteral("F4ABC@shack"));
        QVERIFY(crypto::fingerprint(pub).startsWith(QStringLiteral("SHA256:")));
    }

    void passwordProof()
    {
        const crypto::PasswordVerifier v = crypto::makeVerifier(QStringLiteral("correct horse"), 1000);
        QVERIFY(v.isValid());
        const QByteArray msg = crypto::authMessage(2, QStringLiteral("F4ABC"), QStringLiteral("F4XYZ-10"),
                                                   QStringLiteral("yoann"), QByteArray(16, 'a'),
                                                   QByteArray(16, 'b'), QByteArray(32, 'c'));
        const QByteArray proof = crypto::passwordProof(QStringLiteral("correct horse"), v.salt, v.iterations, msg);
        QVERIFY(crypto::checkPasswordProof(v, msg, proof));
        const QByteArray wrong = crypto::passwordProof(QStringLiteral("correct hors"), v.salt, v.iterations, msg);
        QVERIFY(!crypto::checkPasswordProof(v, msg, wrong));
        // Bound to the session: another nonce, another message.
        const QByteArray other = crypto::authMessage(2, QStringLiteral("F4ABC"), QStringLiteral("F4XYZ-10"),
                                                     QStringLiteral("yoann"), QByteArray(16, 'a'),
                                                     QByteArray(16, 'z'), QByteArray(32, 'c'));
        QVERIFY(!crypto::checkPasswordProof(v, other, proof));
    }

    void deflateStream()
    {
        Deflater z;
        Inflater u;
        QByteArray total;
        for (int i = 0; i < 50; ++i) {
            const QByteArray msg = QStringLiteral("drwxr-xr-x  2 f4abc f4abc  4096 Dec 10 09:%1 Documents\r\n")
                                       .arg(i, 2, 10, QLatin1Char('0')).toUtf8();
            bool ok = false;
            const QByteArray c = z.compress(msg, &ok);
            QVERIFY(ok);
            const QByteArray d = u.decompress(c, &ok);
            QVERIFY(ok);
            QCOMPARE(d, msg);
            total += c;
        }
        // Repetitive listings compress well across messages.
        QVERIFY(total.size() < 50 * 60 / 2);
    }

    void codecOverLoopback()
    {
        auto [a, b] = LoopbackTransport::pair(QStringLiteral("A"), QStringLiteral("B"), this);
        SessionCodec ca(a), cb(b);
        ca.setCompression(true);
        QSignalSpy spy(&cb, &SessionCodec::message);
        const QByteArray big(5000, 'x');
        ca.sendStream(rsh::Data, QByteArray("short"));
        ca.sendStream(rsh::Data, big);
        ca.send(rsh::Resize, rsh::encodeSize(80, 25));
        ca.sendStream(rsh::Line, QByteArray("ls -la /var/log/journal/some/long/path"));
        QTRY_COMPARE(spy.count(), 4);
        QCOMPARE(spy.at(0).at(1).toByteArray(), QByteArray("short"));
        QCOMPARE(spy.at(1).at(1).toByteArray(), big);
        QCOMPARE(spy.at(2).at(0).value<quint8>(), quint8(rsh::Resize));
        QCOMPARE(spy.at(3).at(0).value<quint8>(), quint8(rsh::Line));
        QVERIFY(ca.wireOut() < ca.rawOut());
    }

    void echoSuppression()
    {
        EchoSuppressor e;
        e.expect("ls -la");
        QCOMPARE(e.filter("ls -"), QByteArray());
        QCOMPARE(e.filter("la\r\ntotal 8\r\n"), QByteArray("total 8\r\n"));
        QVERIFY(!e.active());

        // bash 5 with bracketed paste: the sequences pass, the echo does not.
        e.expect("pwd");
        QCOMPARE(e.filter("pwd\r\n\x1b[?2004l\r/home/f4abc\r\n"), QByteArray("\x1b[?2004l\r/home/f4abc\r\n"));

        // No echo at all (a password prompt): the output is not touched.
        e.expect("secret");
        QCOMPARE(e.filter("\r\nsudo: ok\r\n"), QByteArray("\r\nsudo: ok\r\n"));
        QVERIFY(!e.active());
    }

    void batcher()
    {
        Batcher b;
        b.setDelay(50);
        b.setMaxSize(10);
        QSignalSpy spy(&b, &Batcher::ready);
        b.append("abc");
        b.append("def");
        QCOMPARE(spy.count(), 0);
        QTRY_COMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toByteArray(), QByteArray("abcdef"));
        b.append("0123456789AB");
        QCOMPARE(spy.count(), 2);
    }

    void callsigns()
    {
        QCOMPARE(callsign::normalize(QStringLiteral(" f4abc-0 ")), QStringLiteral("F4ABC"));
        QVERIFY(callsign::isValid(QStringLiteral("F4ABC-15")));
        QVERIFY(!callsign::isValid(QStringLiteral("F4ABC-16")));
        QVERIFY(!callsign::isValid(QStringLiteral("F4ABCDEF")));
        QVERIFY(callsign::matches(QStringLiteral("F4ABC-*"), QStringLiteral("F4ABC-7")));
        QVERIFY(callsign::matches(QStringLiteral("F4ABC-*"), QStringLiteral("F4ABC")));
        QVERIFY(!callsign::matches(QStringLiteral("F4ABC-*"), QStringLiteral("F4ABD-7")));
        QVERIFY(callsign::matches(QStringLiteral("F4ABC"), QStringLiteral("f4abc-0")));
        QVERIFY(!callsign::matches(QStringLiteral("F4ABC"), QStringLiteral("F4ABC-1")));
        QVERIFY(callsign::matches(QStringLiteral("*"), QStringLiteral("F4ABC-1")));
        QCOMPARE(callsign::normalizePath(QStringLiteral("wide1-1, f1zzz  bad*call")), QStringLiteral("WIDE1-1,F1ZZZ"));
    }
};

QTEST_GUILESS_MAIN(TestProtocol)
#include "tst_protocol.moc"
