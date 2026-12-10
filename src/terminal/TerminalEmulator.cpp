/*
 * TerminalEmulator.cpp - the screen of an xterm-compatible terminal.
 *
 * The parser follows the state diagram of the DEC terminals as documented
 * by Paul Williams (vt100.net): ground, escape, CSI with parameters and
 * intermediates, OSC strings and the other string commands, which are
 * swallowed.  Control characters act in every state.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "TerminalEmulator.h"

#include <algorithm>

namespace {

// DEC special graphics: the line-drawing set selected with ESC ( 0.
char32_t decGraphic(char32_t c)
{
    static const char32_t map[] = {
        U'◆', U'▒', U'␉', U'␌', U'␍', U'␊', U'°', U'±', // ` a b c d e f g
        U'␤', U'␋', U'┘', U'┐', U'┌', U'└', U'┼', U'⎺', // h i j k l m n o
        U'⎻', U'─', U'⎼', U'⎽', U'├', U'┤', U'┴', U'┬', // p q r s t u v w
        U'│', U'≤', U'≥', U'π', U'≠', U'£', U'·'              // x y z { | } ~
    };
    if (c >= 0x60 && c <= 0x7e) return map[c - 0x60];
    return c;
}

} // namespace

TerminalEmulator::TerminalEmulator(int cols, int rows, QObject *parent)
    : QObject(parent), m_cols(qMax(2, cols)), m_rows(qMax(2, rows))
{
    reset();
}

TerminalEmulator::Cell TerminalEmulator::blankCell() const
{
    // Erased cells take the current background, as on a real terminal.
    Cell c;
    c.bg = m_pen.bg;
    return c;
}

TerminalEmulator::Line TerminalEmulator::blankLine() const
{
    return Line(m_cols, blankCell());
}

void TerminalEmulator::reset()
{
    m_pen = Cell();
    m_screen = QVector<Line>(m_rows, Line(m_cols, Cell()));
    m_altScreen = QVector<Line>(m_rows, Line(m_cols, Cell()));
    m_alt = false;
    m_cx = m_cy = 0;
    m_wrapPending = false;
    m_top = 0;
    m_bottom = m_rows - 1;
    m_originMode = false;
    m_autoWrap = true;
    m_insertMode = false;
    m_cursorVisible = true;
    m_appCursor = false;
    m_appKeypad = false;
    m_bracketedPaste = false;
    m_g0Graphics = m_g1Graphics = m_shiftOut = false;
    m_tabs = QVector<bool>(m_cols, false);
    for (int i = 8; i < m_cols; i += 8) m_tabs[i] = true;
    m_saved = Saved();
    m_savedAlt = Saved();
    m_state = State::Ground;
    m_utf8Need = 0;
    m_dirty = true;
}

void TerminalEmulator::clearScrollback()
{
    m_scrollback.clear();
    emit changed();
}

void TerminalEmulator::setScrollbackLimit(int lines)
{
    m_scrollbackLimit = qMax(0, lines);
    while (int(m_scrollback.size()) > m_scrollbackLimit) m_scrollback.pop_front();
}

void TerminalEmulator::resize(int cols, int rows)
{
    cols = qBound(2, cols, 1000);
    rows = qBound(2, rows, 1000);
    if (cols == m_cols && rows == m_rows) return;

    auto fit = [cols](Line &l) {
        if (l.size() > cols) l.resize(cols);
        else while (l.size() < cols) l.append(Cell());
    };
    // Fewer rows: the lines above the cursor go to the scrollback first,
    // so the cursor line stays on screen.
    if (rows < m_rows) {
        int excess = m_rows - rows;
        int fromTop = qMin(excess, qMax(0, m_cy - rows + 1));
        for (int i = 0; i < fromTop; ++i) {
            if (!m_alt) {
                m_scrollback.push_back(m_screen.first());
                if (int(m_scrollback.size()) > m_scrollbackLimit) m_scrollback.pop_front();
            }
            m_screen.removeFirst();
            m_altScreen.removeFirst();
        }
        m_cy -= fromTop;
        excess -= fromTop;
        for (int i = 0; i < excess; ++i) {
            m_screen.removeLast();
            m_altScreen.removeLast();
        }
    } else {
        for (int i = m_rows; i < rows; ++i) {
            m_screen.append(Line(cols, Cell()));
            m_altScreen.append(Line(cols, Cell()));
        }
    }
    for (Line &l : m_screen) fit(l);
    for (Line &l : m_altScreen) fit(l);
    for (Line &l : m_scrollback) fit(l);
    m_cols = cols;
    m_rows = rows;
    m_tabs = QVector<bool>(m_cols, false);
    for (int i = 8; i < m_cols; i += 8) m_tabs[i] = true;
    m_top = 0;
    m_bottom = m_rows - 1;
    clampCursor();
    m_wrapPending = false;
    emit changed();
}

const TerminalEmulator::Line &TerminalEmulator::lineAt(int index) const
{
    static const Line empty;
    const int sb = scrollbackSize();
    if (index < 0) return empty;
    if (index < sb) return m_scrollback[size_t(index)];
    const int y = index - sb;
    if (y >= m_rows) return empty;
    return m_alt ? m_altScreen[y] : m_screen[y];
}

QString TerminalEmulator::lineText(int index, int fromCol, int toCol) const
{
    const Line &l = lineAt(index);
    if (toCol < 0 || toCol > l.size()) toCol = int(l.size());
    QString out;
    for (int x = qMax(0, fromCol); x < toCol; ++x) {
        const char32_t c = l[x].ch;
        out += QString::fromUcs4(&c, 1);
    }
    while (out.endsWith(QLatin1Char(' '))) out.chop(1);
    return out;
}

void TerminalEmulator::moveTo(int x, int y)
{
    m_cx = x;
    m_cy = y;
    m_wrapPending = false;
    clampCursor();
}

void TerminalEmulator::clampCursor()
{
    m_cx = qBound(0, m_cx, m_cols - 1);
    if (m_originMode) m_cy = qBound(m_top, m_cy, m_bottom);
    else m_cy = qBound(0, m_cy, m_rows - 1);
}

int TerminalEmulator::param(int i, int def) const
{
    if (i >= m_params.size() || m_params[i] < 0) return def;
    return m_params[i];
}


// ---- Input ---------------------------------------------------------------------------

void TerminalEmulator::feed(const QByteArray &data)
{
    for (const char ch : data) {
        const quint8 b = quint8(ch);

        // UTF-8 continuation bytes complete a character in the ground state.
        if (m_utf8Need > 0) {
            if ((b & 0xc0) == 0x80) {
                m_utf8 = (m_utf8 << 6) | (b & 0x3f);
                if (--m_utf8Need == 0) {
                    if (m_state == State::Ground) putChar(char32_t(m_utf8));
                    else if (m_state == State::Osc) m_osc.append(QString::fromUcs4(reinterpret_cast<const char32_t *>(&m_utf8), 1).toUtf8());
                }
                continue;
            }
            m_utf8Need = 0;
            if (m_state == State::Ground) putChar(U'�');
        }

        // Control characters act everywhere (except inside strings, where
        // BEL and ESC end them).
        if (b < 0x20 || b == 0x7f) {
            if (m_state == State::Osc) {
                if (b == 0x07) { oscDispatch(); m_state = State::Ground; }
                else if (b == 0x1b) m_state = State::OscEsc;
                continue;
            }
            if (m_state == State::String) {
                if (b == 0x1b) m_state = State::StringEsc;
                else if (b == 0x07) m_state = State::Ground;
                continue;
            }
            if (b == 0x1b) {
                m_state = State::Escape;
                m_intermediate.clear();
                continue;
            }
            if (b == 0x18 || b == 0x1a) {   // CAN, SUB: abort a sequence
                m_state = State::Ground;
                continue;
            }
            control(char(b));
            continue;
        }

        switch (m_state) {
        case State::Ground:
            if (b < 0x80) putChar(char32_t(b));
            else if ((b & 0xe0) == 0xc0) { m_utf8 = b & 0x1f; m_utf8Need = 1; }
            else if ((b & 0xf0) == 0xe0) { m_utf8 = b & 0x0f; m_utf8Need = 2; }
            else if ((b & 0xf8) == 0xf0) { m_utf8 = b & 0x07; m_utf8Need = 3; }
            else putChar(U'�');
            break;

        case State::Escape:
            if (b >= 0x20 && b <= 0x2f) {
                m_intermediate.append(char(b));
                m_state = State::EscInter;
            } else if (b == '[') {
                m_state = State::Csi;
                m_params.clear();
                m_intermediate.clear();
                m_private = 0;
            } else if (b == ']') {
                m_state = State::Osc;
                m_osc.clear();
            } else if (b == 'P' || b == 'X' || b == '^' || b == '_') {
                m_state = State::String;     // DCS, SOS, PM, APC: ignored
            } else {
                m_state = State::Ground;
                escDispatch(char(b));
            }
            break;

        case State::EscInter:
            if (b >= 0x20 && b <= 0x2f) {
                m_intermediate.append(char(b));
            } else {
                m_state = State::Ground;
                escDispatch(char(b));
            }
            break;

        case State::Csi:
            if (b >= '0' && b <= '9') {
                if (m_params.isEmpty()) m_params.append(-1);
                int &p = m_params.last();
                p = (p < 0 ? 0 : p) * 10 + (b - '0');
                if (p > 99999) p = 99999;
            } else if (b == ';' || b == ':') {
                if (m_params.isEmpty()) m_params.append(-1);
                m_params.append(-1);
            } else if (b >= 0x3c && b <= 0x3f) {
                m_private = char(b);
            } else if (b >= 0x20 && b <= 0x2f) {
                m_intermediate.append(char(b));
            } else if (b >= 0x40 && b <= 0x7e) {
                m_state = State::Ground;
                csiDispatch(char(b));
            } else {
                m_state = State::Ground;
            }
            break;

        case State::Osc:
            if (b >= 0x80) {
                if ((b & 0xe0) == 0xc0) { m_utf8 = b & 0x1f; m_utf8Need = 1; }
                else if ((b & 0xf0) == 0xe0) { m_utf8 = b & 0x0f; m_utf8Need = 2; }
                else if ((b & 0xf8) == 0xf0) { m_utf8 = b & 0x07; m_utf8Need = 3; }
            } else if (m_osc.size() < 4096) {
                m_osc.append(char(b));
            }
            break;

        case State::OscEsc:
            if (b == '\\') oscDispatch();
            m_state = State::Ground;
            break;

        case State::String:
            break;

        case State::StringEsc:
            m_state = (b == '\\') ? State::Ground : State::String;
            break;
        }
    }
    if (m_dirty) {
        m_dirty = false;
        emit changed();
    }
}

void TerminalEmulator::putChar(char32_t c)
{
    const bool graphics = m_shiftOut ? m_g1Graphics : m_g0Graphics;
    if (graphics) c = decGraphic(c);
    if (m_wrapPending) {
        if (m_autoWrap) {
            m_cx = 0;
            lineFeed();
        }
        m_wrapPending = false;
    }
    Line &l = screenLine(m_cy);
    if (m_insertMode) {
        l.insert(m_cx, m_pen);
        l.resize(m_cols);
    }
    Cell cell = m_pen;
    cell.ch = c;
    l[m_cx] = cell;
    m_lastChar = c;
    if (m_cx >= m_cols - 1) m_wrapPending = true;
    else ++m_cx;
    m_dirty = true;
}

void TerminalEmulator::control(char c)
{
    switch (c) {
    case 0x07: emit bell(); break;
    case 0x08:                                // BS
        if (m_wrapPending) m_wrapPending = false;
        else if (m_cx > 0) --m_cx;
        break;
    case 0x09: {                              // HT
        int x = m_cx + 1;
        while (x < m_cols - 1 && !m_tabs[x]) ++x;
        m_cx = qMin(x, m_cols - 1);
        m_wrapPending = false;
        break;
    }
    case 0x0a: case 0x0b: case 0x0c:          // LF, VT, FF
        lineFeed();
        break;
    case 0x0d: carriageReturn(); break;
    case 0x0e: m_shiftOut = true; break;      // SO: G1
    case 0x0f: m_shiftOut = false; break;     // SI: G0
    default: break;
    }
    m_dirty = true;
}

void TerminalEmulator::escDispatch(char c)
{
    if (!m_intermediate.isEmpty()) {
        const char i = m_intermediate.at(0);
        if (i == '(') m_g0Graphics = (c == '0');
        else if (i == ')') m_g1Graphics = (c == '0');
        else if (i == '#' && c == '8') {      // DECALN: fill with E
            for (Line &l : screen()) for (Cell &x : l) { x = Cell(); x.ch = U'E'; }
        }
        m_dirty = true;
        return;
    }
    switch (c) {
    case '7': saveCursor(); break;
    case '8': restoreCursor(); break;
    case 'D': lineFeed(); break;                       // IND
    case 'E': carriageReturn(); lineFeed(); break;     // NEL
    case 'M': reverseIndex(); break;                   // RI
    case 'H': if (m_cx < m_tabs.size()) m_tabs[m_cx] = true; break;  // HTS
    case 'c': {                                        // RIS
        const bool hadAlt = m_alt;
        reset();
        Q_UNUSED(hadAlt);
        break;
    }
    case '=': m_appKeypad = true; break;
    case '>': m_appKeypad = false; break;
    default: break;
    }
    m_dirty = true;
}

void TerminalEmulator::oscDispatch()
{
    const int semi = m_osc.indexOf(';');
    if (semi < 0) return;
    const int code = m_osc.left(semi).toInt();
    if (code == 0 || code == 2) {
        m_title = QString::fromUtf8(m_osc.mid(semi + 1));
        emit titleChanged(m_title);
    }
}

void TerminalEmulator::csiDispatch(char f)
{
    m_dirty = true;
    if (!m_intermediate.isEmpty()) {
        // DECSCUSR (cursor style, "CSI n SP q") and the like: nothing to do.
        if (m_intermediate == "!" && f == 'p') {       // DECSTR, soft reset
            m_pen = Cell();
            m_insertMode = false;
            m_originMode = false;
            m_autoWrap = true;
            m_cursorVisible = true;
            m_appCursor = false;
            m_top = 0;
            m_bottom = m_rows - 1;
        }
        return;
    }
    if (m_private == '?' || m_private == '>' || m_private == '=' || m_private == '<') {
        if (m_private == '?' && (f == 'h' || f == 'l')) setMode(f == 'h');
        else if (m_private == '>' && f == 'c') emit reply("\x1b[>0;276;0c");
        return;
    }

    const int n1 = qMax(1, param(0, 1));
    switch (f) {
    case '@': {                                       // ICH
        Line &l = screenLine(m_cy);
        for (int i = 0; i < n1 && m_cx < m_cols; ++i) l.insert(m_cx, blankCell());
        l.resize(m_cols);
        break;
    }
    case 'A': moveTo(m_cx, qMax(m_cy - n1, m_cy >= m_top ? m_top : 0)); break;          // CUU
    case 'B': moveTo(m_cx, qMin(m_cy + n1, m_cy <= m_bottom ? m_bottom : m_rows - 1)); break; // CUD
    case 'C': case 'a': moveTo(m_cx + n1, m_cy); break;                                   // CUF, HPR
    case 'D': moveTo(m_cx - n1, m_cy); break;                                             // CUB
    case 'E': moveTo(0, qMin(m_cy + n1, m_bottom)); break;                                // CNL
    case 'F': moveTo(0, qMax(m_cy - n1, m_top)); break;                                   // CPL
    case 'G': case '`': moveTo(n1 - 1, m_cy); break;                                      // CHA, HPA
    case 'H': case 'f': {                                                                  // CUP
        const int row = qMax(1, param(0, 1)) - 1 + (m_originMode ? m_top : 0);
        moveTo(qMax(1, param(1, 1)) - 1, row);
        break;
    }
    case 'I': for (int i = 0; i < n1; ++i) control(0x09); break;                          // CHT
    case 'Z': {                                                                            // CBT
        for (int i = 0; i < n1; ++i) {
            int x = m_cx - 1;
            while (x > 0 && !m_tabs[x]) --x;
            m_cx = qMax(0, x);
        }
        m_wrapPending = false;
        break;
    }
    case 'J': eraseDisplay(param(0, 0)); break;
    case 'K': eraseLine(param(0, 0)); break;
    case 'L':                                                                              // IL
        if (m_cy >= m_top && m_cy <= m_bottom) {
            for (int i = 0; i < n1; ++i) {
                screen().removeAt(m_bottom);
                screen().insert(m_cy, blankLine());
            }
            m_cx = 0;
            m_wrapPending = false;
        }
        break;
    case 'M':                                                                              // DL
        if (m_cy >= m_top && m_cy <= m_bottom) {
            for (int i = 0; i < n1; ++i) {
                screen().removeAt(m_cy);
                screen().insert(m_bottom, blankLine());
            }
            m_cx = 0;
            m_wrapPending = false;
        }
        break;
    case 'P': {                                                                            // DCH
        Line &l = screenLine(m_cy);
        for (int i = 0; i < n1 && m_cx < l.size(); ++i) {
            l.removeAt(m_cx);
            l.append(blankCell());
        }
        m_wrapPending = false;
        break;
    }
    case 'S': scrollUp(n1); break;                                                         // SU
    case 'T': if (m_params.size() <= 1) scrollDown(n1); break;                             // SD
    case 'X': {                                                                            // ECH
        Line &l = screenLine(m_cy);
        for (int i = 0; i < n1 && m_cx + i < m_cols; ++i) l[m_cx + i] = blankCell();
        m_wrapPending = false;
        break;
    }
    case 'b': for (int i = 0; i < n1 && i < 4096; ++i) putChar(m_lastChar); break;        // REP
    case 'c': if (param(0, 0) == 0) emit reply("\x1b[?1;2c"); break;                       // DA
    case 'd': moveTo(m_cx, n1 - 1 + (m_originMode ? m_top : 0)); break;                   // VPA
    case 'e': moveTo(m_cx, m_cy + n1); break;                                              // VPR
    case 'g':                                                                              // TBC
        if (param(0, 0) == 0 && m_cx < m_tabs.size()) m_tabs[m_cx] = false;
        else if (param(0, 0) == 3) m_tabs.fill(false);
        break;
    case 'h': case 'l':
        if (param(0, 0) == 4) m_insertMode = (f == 'h');
        break;
    case 'm': sgr(); break;
    case 'n':                                                                              // DSR
        if (param(0, 0) == 5) emit reply("\x1b[0n");
        else if (param(0, 0) == 6) {
            const int row = m_cy + 1 - (m_originMode ? m_top : 0);
            emit reply(QStringLiteral("\x1b[%1;%2R").arg(row).arg(m_cx + 1).toLatin1());
        }
        break;
    case 'r': {                                                                            // DECSTBM
        const int top = qMax(1, param(0, 1)) - 1;
        const int bottom = qMin(m_rows, param(1, m_rows) <= 0 ? m_rows : param(1, m_rows)) - 1;
        if (top < bottom) {
            m_top = top;
            m_bottom = bottom;
            moveTo(0, m_originMode ? m_top : 0);
        }
        break;
    }
    case 's': saveCursor(); break;
    case 'u': restoreCursor(); break;
    default: break;
    }
}

void TerminalEmulator::setMode(bool on)
{
    for (int i = 0; i < qMax(1, int(m_params.size())); ++i) {
        switch (param(i, 0)) {
        case 1: m_appCursor = on; break;
        case 6: m_originMode = on; moveTo(0, on ? m_top : 0); break;
        case 7: m_autoWrap = on; break;
        case 25: m_cursorVisible = on; break;
        case 47: case 1047: switchAlt(on, false, on); break;
        case 1048: if (on) saveCursor(); else restoreCursor(); break;
        case 1049: switchAlt(on, true, true); break;
        case 2004: m_bracketedPaste = on; break;
        default: break;   // mouse reporting, focus events, ...: not supported
        }
    }
}

void TerminalEmulator::switchAlt(bool on, bool saveRestore, bool clear)
{
    if (on == m_alt) return;
    if (on) {
        if (saveRestore) saveCursor();
        m_alt = true;
        if (clear) {
            for (Line &l : m_altScreen) l = Line(m_cols, Cell());
        }
    } else {
        m_alt = false;
        if (saveRestore) restoreCursor();
    }
    m_top = 0;
    m_bottom = m_rows - 1;
    m_wrapPending = false;
}

void TerminalEmulator::sgr()
{
    if (m_params.isEmpty()) {
        m_pen = Cell();
        return;
    }
    for (int i = 0; i < m_params.size(); ++i) {
        const int p = qMax(0, m_params[i]);
        switch (p) {
        case 0: { const char32_t ch = m_pen.ch; m_pen = Cell(); m_pen.ch = ch; break; }
        case 1: m_pen.attr |= Bold; break;
        case 2: m_pen.attr |= Dim; break;
        case 3: m_pen.attr |= Italic; break;
        case 4: m_pen.attr |= Underline; break;
        case 5: case 6: m_pen.attr |= Blink; break;
        case 7: m_pen.attr |= Inverse; break;
        case 8: m_pen.attr |= Hidden; break;
        case 9: m_pen.attr |= Strike; break;
        case 21: case 22: m_pen.attr &= quint16(~(Bold | Dim)); break;
        case 23: m_pen.attr &= quint16(~Italic); break;
        case 24: m_pen.attr &= quint16(~Underline); break;
        case 25: m_pen.attr &= quint16(~Blink); break;
        case 27: m_pen.attr &= quint16(~Inverse); break;
        case 28: m_pen.attr &= quint16(~Hidden); break;
        case 29: m_pen.attr &= quint16(~Strike); break;
        case 39: m_pen.fg = DefaultFg; break;
        case 49: m_pen.bg = DefaultBg; break;
        case 38: case 48: {
            quint32 color = 0;
            bool ok = false;
            if (param(i + 1, -1) == 5 && i + 2 < m_params.size()) {
                color = quint32(qBound(0, param(i + 2, 0), 255));
                ok = true;
                i += 2;
            } else if (param(i + 1, -1) == 2 && i + 4 < m_params.size()) {
                color = TrueColor | (quint32(qBound(0, param(i + 2, 0), 255)) << 16)
                        | (quint32(qBound(0, param(i + 3, 0), 255)) << 8) | quint32(qBound(0, param(i + 4, 0), 255));
                ok = true;
                i += 4;
            }
            if (ok) (p == 38 ? m_pen.fg : m_pen.bg) = color;
            break;
        }
        default:
            if (p >= 30 && p <= 37) m_pen.fg = quint32(p - 30);
            else if (p >= 40 && p <= 47) m_pen.bg = quint32(p - 40);
            else if (p >= 90 && p <= 97) m_pen.fg = quint32(p - 90 + 8);
            else if (p >= 100 && p <= 107) m_pen.bg = quint32(p - 100 + 8);
            break;
        }
    }
}


// ---- Screen operations ------------------------------------------------------------------

void TerminalEmulator::lineFeed()
{
    m_wrapPending = false;
    if (m_cy == m_bottom) scrollUp(1);
    else if (m_cy < m_rows - 1) ++m_cy;
    m_dirty = true;
}

void TerminalEmulator::reverseIndex()
{
    m_wrapPending = false;
    if (m_cy == m_top) scrollDown(1);
    else if (m_cy > 0) --m_cy;
    m_dirty = true;
}

void TerminalEmulator::scrollUp(int n)
{
    n = qMin(n, m_bottom - m_top + 1);
    QVector<Line> &s = screen();
    for (int i = 0; i < n; ++i) {
        Line gone = s.takeAt(m_top);
        if (!m_alt && m_top == 0 && m_scrollbackLimit > 0) {
            m_scrollback.push_back(std::move(gone));
            if (int(m_scrollback.size()) > m_scrollbackLimit) m_scrollback.pop_front();
        }
        s.insert(m_bottom, blankLine());
    }
    m_dirty = true;
}

void TerminalEmulator::scrollDown(int n)
{
    n = qMin(n, m_bottom - m_top + 1);
    QVector<Line> &s = screen();
    for (int i = 0; i < n; ++i) {
        s.removeAt(m_bottom);
        s.insert(m_top, blankLine());
    }
    m_dirty = true;
}

void TerminalEmulator::eraseLine(int mode)
{
    Line &l = screenLine(m_cy);
    int from = 0, to = m_cols;
    if (mode == 0) from = m_cx;
    else if (mode == 1) to = m_cx + 1;
    for (int x = from; x < to && x < m_cols; ++x) l[x] = blankCell();
    m_wrapPending = false;
}

void TerminalEmulator::eraseDisplay(int mode)
{
    QVector<Line> &s = screen();
    if (mode == 0) {
        eraseLine(0);
        for (int y = m_cy + 1; y < m_rows; ++y) s[y] = blankLine();
    } else if (mode == 1) {
        eraseLine(1);
        for (int y = 0; y < m_cy; ++y) s[y] = blankLine();
    } else if (mode == 2) {
        for (int y = 0; y < m_rows; ++y) s[y] = blankLine();
    } else if (mode == 3) {
        m_scrollback.clear();
    }
    m_wrapPending = false;
}

void TerminalEmulator::saveCursor()
{
    Saved &s = m_alt ? m_savedAlt : m_saved;
    s.x = m_cx;
    s.y = m_cy;
    s.pen = m_pen;
    s.originMode = m_originMode;
    s.g0Graphics = m_g0Graphics;
    s.g1Graphics = m_g1Graphics;
    s.shiftOut = m_shiftOut;
}

void TerminalEmulator::restoreCursor()
{
    const Saved &s = m_alt ? m_savedAlt : m_saved;
    m_pen = s.pen;
    m_originMode = s.originMode;
    m_g0Graphics = s.g0Graphics;
    m_g1Graphics = s.g1Graphics;
    m_shiftOut = s.shiftOut;
    moveTo(s.x, s.y);
}


// ---- Keyboard ---------------------------------------------------------------------------------

QByteArray TerminalEmulator::encodeKey(int key, Qt::KeyboardModifiers mods, const QString &text) const
{
    const bool ctrl = mods & Qt::ControlModifier;
    const bool alt = mods & Qt::AltModifier;
    const bool shift = mods & Qt::ShiftModifier;
    const int mod = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);

    auto cursorKey = [&](char c) -> QByteArray {
        if (mod > 1) return QByteArray("\x1b[1;") + QByteArray::number(mod) + c;
        return QByteArray(m_appCursor ? "\x1bO" : "\x1b[") + c;
    };
    auto tilde = [&](int n) -> QByteArray {
        if (mod > 1) return "\x1b[" + QByteArray::number(n) + ';' + QByteArray::number(mod) + '~';
        return "\x1b[" + QByteArray::number(n) + '~';
    };

    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter: return alt ? QByteArray("\x1b\r") : QByteArray("\r");
    case Qt::Key_Backspace: return ctrl ? QByteArray("\x08") : (alt ? QByteArray("\x1b\x7f") : QByteArray("\x7f"));
    case Qt::Key_Tab: return shift ? QByteArray("\x1b[Z") : QByteArray("\t");
    case Qt::Key_Backtab: return QByteArray("\x1b[Z");
    case Qt::Key_Escape: return QByteArray("\x1b");
    case Qt::Key_Up: return cursorKey('A');
    case Qt::Key_Down: return cursorKey('B');
    case Qt::Key_Right: return cursorKey('C');
    case Qt::Key_Left: return cursorKey('D');
    case Qt::Key_Home: return cursorKey('H');
    case Qt::Key_End: return cursorKey('F');
    case Qt::Key_Insert: return tilde(2);
    case Qt::Key_Delete: return tilde(3);
    case Qt::Key_PageUp: return tilde(5);
    case Qt::Key_PageDown: return tilde(6);
    case Qt::Key_F1: return mod > 1 ? "\x1b[1;" + QByteArray::number(mod) + 'P' : QByteArray("\x1bOP");
    case Qt::Key_F2: return mod > 1 ? "\x1b[1;" + QByteArray::number(mod) + 'Q' : QByteArray("\x1bOQ");
    case Qt::Key_F3: return mod > 1 ? "\x1b[1;" + QByteArray::number(mod) + 'R' : QByteArray("\x1bOR");
    case Qt::Key_F4: return mod > 1 ? "\x1b[1;" + QByteArray::number(mod) + 'S' : QByteArray("\x1bOS");
    case Qt::Key_F5: return tilde(15);
    case Qt::Key_F6: return tilde(17);
    case Qt::Key_F7: return tilde(18);
    case Qt::Key_F8: return tilde(19);
    case Qt::Key_F9: return tilde(20);
    case Qt::Key_F10: return tilde(21);
    case Qt::Key_F11: return tilde(23);
    case Qt::Key_F12: return tilde(24);
    default: break;
    }

    if (ctrl) {
        if (key >= Qt::Key_A && key <= Qt::Key_Z) {
            QByteArray b(1, char(key - Qt::Key_A + 1));
            return alt ? "\x1b" + b : b;
        }
        switch (key) {
        case Qt::Key_Space: case Qt::Key_At: case Qt::Key_2: return QByteArray(1, '\0');
        case Qt::Key_BracketLeft: case Qt::Key_3: return QByteArray("\x1b");
        case Qt::Key_Backslash: case Qt::Key_4: return QByteArray("\x1c");
        case Qt::Key_BracketRight: case Qt::Key_5: return QByteArray("\x1d");
        case Qt::Key_AsciiCircum: case Qt::Key_6: return QByteArray("\x1e");
        case Qt::Key_Underscore: case Qt::Key_Minus: case Qt::Key_7: return QByteArray("\x1f");
        case Qt::Key_Question: case Qt::Key_8: return QByteArray("\x7f");
        default: break;
        }
    }
    if (text.isEmpty()) return QByteArray();
    const QByteArray t = text.toUtf8();
    return alt ? "\x1b" + t : t;
}

QByteArray TerminalEmulator::encodePaste(const QString &text) const
{
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\r"));
    t.replace(QLatin1Char('\n'), QLatin1Char('\r'));
    QByteArray b = t.toUtf8();
    if (m_bracketedPaste) b = "\x1b[200~" + b + "\x1b[201~";
    return b;
}
