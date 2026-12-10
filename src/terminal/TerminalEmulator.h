/*
 * TerminalEmulator.h - the screen of an xterm-compatible terminal.
 *
 * Takes the byte stream a shell writes (UTF-8 text and escape sequences)
 * and keeps the screen it describes: a grid of cells with colours and
 * attributes, the cursor, a scrollback, the alternate screen full-screen
 * programs switch to.  No drawing here (TerminalView does that), so the
 * parser is tested without a display.
 *
 * What is understood: the VT100/VT220 control set and the xterm extensions
 * shells and the usual full-screen programs (less, nano, vim, htop, mc)
 * use - cursor movement, scroll regions, insert/delete, erase, SGR with 16,
 * 256 and 24-bit colours, the alternate screen, application cursor keys,
 * bracketed paste, line-drawing characters, window titles, status reports.
 * Everything else is parsed and ignored.  Characters are one cell wide.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QVector>
#include <deque>

class TerminalEmulator : public QObject
{
    Q_OBJECT

public:
    // Colours: 0-255 is the xterm palette, TrueColor | 0xRRGGBB a direct
    // colour, DefaultFg / DefaultBg the theme's own.
    static constexpr quint32 TrueColor = 0x1000000;
    static constexpr quint32 DefaultFg = 0x2000000;
    static constexpr quint32 DefaultBg = 0x2000001;

    enum Attr : quint16 {
        Bold = 0x01, Dim = 0x02, Italic = 0x04, Underline = 0x08,
        Blink = 0x10, Inverse = 0x20, Hidden = 0x40, Strike = 0x80
    };

    struct Cell
    {
        char32_t ch = U' ';
        quint32 fg = DefaultFg;
        quint32 bg = DefaultBg;
        quint16 attr = 0;
        bool operator==(const Cell &o) const { return ch == o.ch && fg == o.fg && bg == o.bg && attr == o.attr; }
    };
    using Line = QVector<Cell>;

    explicit TerminalEmulator(int cols = 80, int rows = 24, QObject *parent = nullptr);

    int cols() const { return m_cols; }
    int rows() const { return m_rows; }
    void resize(int cols, int rows);
    void setScrollbackLimit(int lines);

    // Bytes from the host.
    void feed(const QByteArray &data);
    void reset();
    void clearScrollback();

    // Lines for display: index 0 is the oldest scrollback line, the screen
    // starts at scrollbackSize().
    int scrollbackSize() const { return m_alt ? 0 : int(m_scrollback.size()); }
    int totalLines() const { return scrollbackSize() + m_rows; }
    const Line &lineAt(int index) const;
    QString lineText(int index, int fromCol = 0, int toCol = -1) const;

    int cursorX() const { return m_cx; }
    int cursorY() const { return m_cy; }
    bool cursorVisible() const { return m_cursorVisible; }
    bool appCursorKeys() const { return m_appCursor; }
    bool bracketedPaste() const { return m_bracketedPaste; }
    bool altScreen() const { return m_alt; }
    QString title() const { return m_title; }

    // The bytes a key sends, xterm style.  key is a Qt::Key value.
    QByteArray encodeKey(int key, Qt::KeyboardModifiers mods, const QString &text) const;
    // Pasted text, wrapped in the bracketed-paste markers when the program
    // asked for them, with newlines turned into CR.
    QByteArray encodePaste(const QString &text) const;

signals:
    void changed();
    void titleChanged(const QString &title);
    void bell();
    // Answers the terminal must send back (cursor position, device attributes).
    void reply(const QByteArray &data);

private:
    enum class State { Ground, Escape, EscInter, Csi, Osc, OscEsc, String, StringEsc };

    struct Saved
    {
        int x = 0, y = 0;
        Cell pen;
        bool originMode = false;
        bool g0Graphics = false, g1Graphics = false, shiftOut = false;
    };

    Line blankLine() const;
    Cell blankCell() const;
    Line &screenLine(int y) { return m_alt ? m_altScreen[y] : m_screen[y]; }
    QVector<Line> &screen() { return m_alt ? m_altScreen : m_screen; }

    void putChar(char32_t c);
    void control(char c);
    void escDispatch(char c);
    void csiDispatch(char final);
    void oscDispatch();
    void sgr();
    void setMode(bool on);

    void lineFeed();
    void reverseIndex();
    void carriageReturn() { m_cx = 0; m_wrapPending = false; }
    void scrollUp(int n);
    void scrollDown(int n);
    void eraseDisplay(int mode);
    void eraseLine(int mode);
    void moveTo(int x, int y);
    void clampCursor();
    void saveCursor();
    void restoreCursor();
    void switchAlt(bool on, bool saveRestore, bool clear);
    int param(int i, int def) const;

    int m_cols;
    int m_rows;
    int m_scrollbackLimit = 3000;
    QVector<Line> m_screen;
    QVector<Line> m_altScreen;
    std::deque<Line> m_scrollback;
    bool m_alt = false;

    int m_cx = 0, m_cy = 0;
    bool m_wrapPending = false;
    Cell m_pen;
    int m_top = 0, m_bottom = 0;            // scroll region, inclusive
    bool m_originMode = false;
    bool m_autoWrap = true;
    bool m_insertMode = false;
    bool m_cursorVisible = true;
    bool m_appCursor = false;
    bool m_appKeypad = false;
    bool m_bracketedPaste = false;
    bool m_g0Graphics = false, m_g1Graphics = false, m_shiftOut = false;
    QVector<bool> m_tabs;
    Saved m_saved;
    Saved m_savedAlt;
    char32_t m_lastChar = U' ';
    QString m_title;

    State m_state = State::Ground;
    QVector<int> m_params;
    QByteArray m_intermediate;
    char m_private = 0;
    QByteArray m_osc;
    quint32 m_utf8 = 0;
    int m_utf8Need = 0;
    bool m_dirty = false;
};
