/*
 * TerminalView.h - draws a TerminalEmulator in Qt Quick and takes the
 * keyboard for it.
 *
 * A QQuickPaintedItem: one pass of QPainter over the visible lines, runs of
 * cells with the same colours drawn together.  The theme gives the default
 * colours; the 16 ANSI colours follow the xterm palette, adjusted for a
 * light background.
 *
 * Input: key presses become xterm sequences (TerminalEmulator::encodeKey)
 * and leave through keyInput(); the phone's keyboard arrives as input
 * method commits.  Mouse: wheel scrolls the scrollback, a drag selects;
 * touch: a drag scrolls.  Ctrl+Shift+C / Ctrl+Shift+V copy and paste.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QColor>
#include <QFont>
#include <QPointer>
#include <QQuickPaintedItem>

class TerminalEmulator;

class TerminalView : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QObject *terminal READ terminal WRITE setTerminal NOTIFY terminalChanged)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY metricsChanged)
    Q_PROPERTY(QColor foreground READ foreground WRITE setForeground NOTIFY coloursChanged)
    Q_PROPERTY(QColor background READ background WRITE setBackground NOTIFY coloursChanged)
    Q_PROPERTY(QColor cursorColor READ cursorColor WRITE setCursorColor NOTIFY coloursChanged)
    Q_PROPERTY(QColor selectionColor READ selectionColor WRITE setSelectionColor NOTIFY coloursChanged)
    Q_PROPERTY(bool lightTheme READ lightTheme WRITE setLightTheme NOTIFY coloursChanged)
    Q_PROPERTY(bool monochrome READ monochrome WRITE setMonochrome NOTIFY coloursChanged)
    Q_PROPERTY(bool inputEnabled READ inputEnabled WRITE setInputEnabled NOTIFY inputEnabledChanged)
    Q_PROPERTY(int columns READ columns NOTIFY gridChanged)
    Q_PROPERTY(int rows READ rows NOTIFY gridChanged)
    Q_PROPERTY(int scrollOffset READ scrollOffset WRITE setScrollOffset NOTIFY scrollChanged)
    Q_PROPERTY(int scrollMax READ scrollMax NOTIFY scrollChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)

public:
    explicit TerminalView(QQuickItem *parent = nullptr);

    QObject *terminal() const;
    void setTerminal(QObject *t);
    int fontSize() const { return m_fontSize; }
    void setFontSize(int px);
    QColor foreground() const { return m_fg; }
    void setForeground(const QColor &c);
    QColor background() const { return m_bg; }
    void setBackground(const QColor &c);
    QColor cursorColor() const { return m_cursor; }
    void setCursorColor(const QColor &c);
    QColor selectionColor() const { return m_selection; }
    void setSelectionColor(const QColor &c);
    bool lightTheme() const { return m_light; }
    void setLightTheme(bool on);
    bool monochrome() const { return m_mono; }
    void setMonochrome(bool on);
    bool inputEnabled() const { return m_inputEnabled; }
    void setInputEnabled(bool on);
    int columns() const { return m_cols; }
    int rows() const { return m_rows; }
    int scrollOffset() const { return m_scroll; }
    void setScrollOffset(int lines);
    int scrollMax() const;
    bool hasSelection() const { return m_selStart != m_selEnd; }

    Q_INVOKABLE void copySelection();
    Q_INVOKABLE QString selectedText() const;
    Q_INVOKABLE void paste();
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void scrollToBottom() { setScrollOffset(0); }
    // A key from the on-screen key bar: "esc", "tab", "up", "ctrl-c", ...
    Q_INVOKABLE void sendSpecial(const QString &name, bool ctrl = false);

    void paint(QPainter *painter) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

signals:
    void terminalChanged();
    void metricsChanged();
    void coloursChanged();
    void inputEnabledChanged();
    void gridChanged();
    void scrollChanged();
    void selectionChanged();
    // Bytes for the host.
    void keyInput(const QByteArray &data);

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void touchEvent(QTouchEvent *event) override;

private:
    void updateMetrics();
    void updateGrid();
    void onTerminalChanged();
    QColor colour(quint32 c, bool fg, quint16 attr) const;
    QPoint cellAt(const QPointF &pos) const;     // x = column, y = absolute line
    bool selected(int line, int col) const;

    QPointer<TerminalEmulator> m_term;
    int m_fontSize = 13;
    QFont m_font;
    QFont m_bold;
    qreal m_cw = 8;
    qreal m_ch = 16;
    qreal m_ascent = 12;
    int m_cols = 80;
    int m_rows = 24;
    int m_scroll = 0;
    QColor m_fg = QColor(0xdc, 0xe3, 0xe8);
    QColor m_bg = QColor(0x10, 0x14, 0x18);
    QColor m_cursor = QColor(0xe8, 0xa3, 0x3d);
    QColor m_selection = QColor(0x44, 0x66, 0x88);
    bool m_light = false;
    bool m_mono = false;
    bool m_inputEnabled = true;
    QPoint m_selStart;        // (col, absolute line)
    QPoint m_selEnd;
    bool m_selecting = false;
    qreal m_touchY = 0;
    qreal m_touchAccum = 0;
    qreal m_touchMoved = 0;
    int m_lastTotal = 0;
    bool m_ctrlLatched = false;
};
