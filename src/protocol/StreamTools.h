/*
 * StreamTools.h - what makes a shell bearable at 1200 baud.
 *
 * Batcher: every transmission costs a TXDELAY (300 ms is common) before the
 * first useful bit, so one frame per keystroke or per line of output would
 * spend most of the air time keying the transmitter.  Bytes are held for a
 * short delay, or until a size is reached, and go out together.
 *
 * EchoSuppressor: in line mode the client shows what was typed itself, so
 * the copy the shell echoes back would cross the air for nothing.  The
 * server expects that echo after it writes a LINE and drops it from the
 * output - only as long as the output matches what is expected; at the
 * first difference (a shell that redraws, a password prompt that does not
 * echo) it gives up and lets everything through.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

class Batcher : public QObject
{
    Q_OBJECT

public:
    explicit Batcher(QObject *parent = nullptr);

    // delayMs 0 sends at the next pass of the event loop.
    void setDelay(int delayMs) { m_delay = qMax(0, delayMs); }
    void setMaxSize(int bytes) { m_maxSize = qMax(1, bytes); }
    int delay() const { return m_delay; }

    void append(const QByteArray &data);
    void flush();
    int size() const { return int(m_buf.size()); }

signals:
    void ready(const QByteArray &data);

private:
    QByteArray m_buf;
    QTimer m_timer;
    int m_delay = 250;
    int m_maxSize = 1024;
};

class EchoSuppressor
{
public:
    // A line was written to the shell, followed by CR: its echo is expected.
    void expect(const QByteArray &line);
    // Output of the shell, minus the expected echo.
    QByteArray filter(const QByteArray &output);
    void reset() { m_expected.clear(); }
    bool active() const { return !m_expected.isEmpty(); }

private:
    QByteArray m_expected;
    QElapsedTimer m_since;
    int m_escape = 0;   // inside an escape sequence: 1 after ESC, 2 in CSI
};
