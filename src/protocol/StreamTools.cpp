/*
 * StreamTools.cpp - batching and echo suppression.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "StreamTools.h"

Batcher::Batcher(QObject *parent)
    : QObject(parent)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &Batcher::flush);
}

void Batcher::append(const QByteArray &data)
{
    if (data.isEmpty()) return;
    m_buf.append(data);
    if (m_buf.size() >= m_maxSize) {
        flush();
        return;
    }
    // The delay runs from the first byte held, not the last: steady output
    // still leaves at a steady pace.
    if (!m_timer.isActive()) m_timer.start(m_delay);
}

void Batcher::flush()
{
    m_timer.stop();
    if (m_buf.isEmpty()) return;
    const QByteArray out = m_buf;
    m_buf.clear();
    emit ready(out);
}


namespace {
// An echo that has not come back by then is not coming.
constexpr qint64 EchoWindowMs = 5000;
} // namespace

void EchoSuppressor::expect(const QByteArray &line)
{
    if (m_expected.isEmpty() || m_since.elapsed() > EchoWindowMs) m_expected.clear();
    // The terminal driver echoes the CR it receives as CR LF.
    m_expected.append(line);
    m_expected.append("\r\n");
    m_since.start();
    m_escape = 0;
}

QByteArray EchoSuppressor::filter(const QByteArray &output)
{
    if (m_expected.isEmpty()) return output;
    if (m_since.elapsed() > EchoWindowMs) {
        m_expected.clear();
        return output;
    }
    QByteArray out;
    int i = 0;
    for (; i < output.size() && !m_expected.isEmpty(); ++i) {
        const char c = output.at(i);
        // Control sequences the line editor mixes into the echo (bracketed
        // paste on and off, cursor moves) are passed through untouched and
        // do not count against the match.
        if (m_escape == 1) {
            out.append(c);
            m_escape = (c == '[' || c == ']') ? 2 : 0;
            continue;
        }
        if (m_escape == 2) {
            out.append(c);
            if ((c >= 0x40 && c <= 0x7e) || c == '\a') m_escape = 0;
            continue;
        }
        if (c == '\x1b') {
            out.append(c);
            m_escape = 1;
            continue;
        }
        if (c == m_expected.at(0)) {
            m_expected.remove(0, 1);
            continue;
        }
        // An extra CR before the expected LF (some line editors send CR CR LF).
        if (c == '\r' && m_expected.at(0) == '\n') continue;
        // Anything else: this is not (or no longer) the echo.
        m_expected.clear();
        break;
    }
    out.append(output.mid(i));
    return out;
}
