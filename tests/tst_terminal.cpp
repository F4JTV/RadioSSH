/*
 * tst_terminal.cpp - the terminal emulator against the sequences shells
 * and full-screen programs send.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "TerminalEmulator.h"

#include <QSignalSpy>
#include <QTest>

class TestTerminal : public QObject
{
    Q_OBJECT

    static QString row(const TerminalEmulator &t, int y) { return t.lineText(t.scrollbackSize() + y); }

private slots:
    void text()
    {
        TerminalEmulator t(20, 5);
        t.feed("hello\r\nworld");
        QCOMPARE(row(t, 0), QStringLiteral("hello"));
        QCOMPARE(row(t, 1), QStringLiteral("world"));
        QCOMPARE(t.cursorX(), 5);
        QCOMPARE(t.cursorY(), 1);
    }

    void wrapAndScroll()
    {
        TerminalEmulator t(10, 3);
        t.feed("0123456789AB");
        QCOMPARE(row(t, 0), QStringLiteral("0123456789"));
        QCOMPARE(row(t, 1), QStringLiteral("AB"));
        t.feed("\r\nline3\r\nline4");
        QCOMPARE(t.scrollbackSize(), 1);
        QCOMPARE(t.lineText(0), QStringLiteral("0123456789"));
        QCOMPARE(row(t, 2), QStringLiteral("line4"));
    }

    void cursorAndErase()
    {
        TerminalEmulator t(20, 5);
        t.feed("abcdefgh\x1b[1;4H\x1b[K");
        QCOMPARE(row(t, 0), QStringLiteral("abc"));
        t.feed("\x1b[3;2Hx\x1b[2J");
        QCOMPARE(row(t, 2), QString());
        QCOMPARE(t.cursorY(), 2);
        t.feed("\x1b[H12345\x1b[2D\x1b[P");
        QCOMPARE(row(t, 0), QStringLiteral("1235"));
        t.feed("\x1b[@");
        QCOMPARE(row(t, 0), QStringLiteral("123 5"));
    }

    void colours()
    {
        TerminalEmulator t(20, 3);
        t.feed("\x1b[1;31mR\x1b[38;5;208mO\x1b[38;2;1;2;3mT\x1b[0mN");
        const auto &l = t.lineAt(0);
        QCOMPARE(l[0].fg, quint32(1));
        QVERIFY(l[0].attr & TerminalEmulator::Bold);
        QCOMPARE(l[1].fg, quint32(208));
        QCOMPARE(l[2].fg, TerminalEmulator::TrueColor | 0x010203u);
        QCOMPARE(l[3].fg, TerminalEmulator::DefaultFg);
        QCOMPARE(l[3].attr, quint16(0));
    }

    void scrollRegion()
    {
        TerminalEmulator t(10, 5);
        t.feed("a\r\nb\r\nc\r\nd\r\ne");
        t.feed("\x1b[2;4r\x1b[4;1H\n");       // region rows 2-4, line feed at its bottom
        QCOMPARE(row(t, 0), QStringLiteral("a"));
        QCOMPARE(row(t, 1), QStringLiteral("c"));
        QCOMPARE(row(t, 2), QStringLiteral("d"));
        QCOMPARE(row(t, 3), QString());
        QCOMPARE(row(t, 4), QStringLiteral("e"));
        QCOMPARE(t.scrollbackSize(), 0);       // a region scroll keeps nothing
    }

    void altScreen()
    {
        TerminalEmulator t(10, 3);
        t.feed("shell$ ");
        t.feed("\x1b[?1049h\x1b[Hfull");
        QVERIFY(t.altScreen());
        QCOMPARE(row(t, 0), QStringLiteral("full"));
        t.feed("\x1b[?1049l");
        QVERIFY(!t.altScreen());
        QCOMPARE(row(t, 0), QStringLiteral("shell$"));
        QCOMPARE(t.cursorX(), 7);
    }

    void replies()
    {
        TerminalEmulator t(80, 24);
        QSignalSpy spy(&t, &TerminalEmulator::reply);
        t.feed("\x1b[5;10H\x1b[6n\x1b[c");
        QCOMPARE(spy.count(), 2);
        QCOMPARE(spy.at(0).at(0).toByteArray(), QByteArray("\x1b[5;10R"));
        QCOMPARE(spy.at(1).at(0).toByteArray(), QByteArray("\x1b[?1;2c"));
    }

    void utf8AndGraphics()
    {
        TerminalEmulator t(20, 3);
        t.feed("caf\xc3\xa9 \xe2\x82\xac");
        QCOMPARE(row(t, 0), QString::fromUtf8("caf\xc3\xa9 \xe2\x82\xac"));
        t.feed("\r\n\x1b(0lqk\x1b(B");
        QCOMPARE(row(t, 1), QString::fromUtf8("\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x90"));
        // Split across feeds.
        t.feed("\r\n\xc3");
        t.feed("\xa0");
        QCOMPARE(row(t, 2), QString::fromUtf8("\xc3\xa0"));
    }

    void titleAndModes()
    {
        TerminalEmulator t(20, 3);
        QSignalSpy spy(&t, &TerminalEmulator::titleChanged);
        t.feed("\x1b]0;f4abc@pi: ~\x07\x1b[?1h\x1b[?2004h\x1b[?25l");
        QCOMPARE(spy.count(), 1);
        QCOMPARE(t.title(), QStringLiteral("f4abc@pi: ~"));
        QVERIFY(t.appCursorKeys());
        QVERIFY(t.bracketedPaste());
        QVERIFY(!t.cursorVisible());
        QCOMPARE(t.encodeKey(Qt::Key_Up, Qt::NoModifier, QString()), QByteArray("\x1bOA"));
        QCOMPARE(t.encodeKey(Qt::Key_Up, Qt::ControlModifier, QString()), QByteArray("\x1b[1;5A"));
        QCOMPARE(t.encodeKey(Qt::Key_C, Qt::ControlModifier, QStringLiteral("c")), QByteArray("\x03"));
        QCOMPARE(t.encodePaste(QStringLiteral("a\nb")), QByteArray("\x1b[200~a\rb\x1b[201~"));
        // ST-terminated OSC.
        t.feed("\x1b]2;other\x1b\\");
        QCOMPARE(t.title(), QStringLiteral("other"));
    }

    void resize()
    {
        TerminalEmulator t(10, 5);
        t.feed("1\r\n2\r\n3\r\n4\r\n5");
        t.resize(8, 3);
        QCOMPARE(t.rows(), 3);
        QCOMPARE(row(t, 2), QStringLiteral("5"));
        QCOMPARE(t.cursorY(), 2);
        QCOMPARE(t.scrollbackSize(), 2);
        t.resize(12, 6);
        QCOMPARE(t.rows(), 6);
        QCOMPARE(row(t, 2), QStringLiteral("5"));
    }
};

QTEST_GUILESS_MAIN(TestTerminal)
#include "tst_terminal.moc"
