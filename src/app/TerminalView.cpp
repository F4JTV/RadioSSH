/*
 * TerminalView.cpp - draws a TerminalEmulator in Qt Quick.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "TerminalView.h"
#include "TerminalEmulator.h"

#include <QClipboard>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHash>
#include <QInputMethodEvent>
#include <QPainter>
#include <QStyleHints>

namespace {

// The xterm palette: 16 named colours, a 6x6x6 cube, 24 greys.
QColor xterm(int i)
{
    static const QRgb base[16] = {
        0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5,
        0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff};
    if (i < 16) return QColor(base[i]);
    if (i < 232) {
        const int v = i - 16;
        auto level = [](int n) { return n == 0 ? 0 : 55 + n * 40; };
        return QColor(level(v / 36), level((v / 6) % 6), level(v % 6));
    }
    const int g = 8 + (i - 232) * 10;
    return QColor(g, g, g);
}

// Darker versions of the bright colours for a light background, where
// yellow and white text would vanish.
QColor xtermOnLight(int i)
{
    static const QRgb base[16] = {
        0x000000, 0xb3261e, 0x0a7d4f, 0x8a6d00, 0x1a5fb4, 0x9a2f9a, 0x0b7a91, 0x555555,
        0x444444, 0xd32f2f, 0x15924f, 0x9e7c00, 0x2470d0, 0xb03ab0, 0x13879f, 0x222222};
    return i < 16 ? QColor(base[i]) : xterm(i);
}

} // namespace

TerminalView::TerminalView(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setFlag(ItemAcceptsInputMethod, true);
    setFlag(ItemIsFocusScope, false);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
    setAcceptTouchEvents(true);
    setActiveFocusOnTab(true);
    setOpaquePainting(true);
    setAntialiasing(false);
    updateMetrics();
}

QObject *TerminalView::terminal() const
{
    return m_term;
}

void TerminalView::setTerminal(QObject *t)
{
    auto *term = qobject_cast<TerminalEmulator *>(t);
    if (term == m_term) return;
    if (m_term) m_term->disconnect(this);
    m_term = term;
    if (m_term) {
        connect(m_term, &TerminalEmulator::changed, this, &TerminalView::onTerminalChanged);
        m_term->resize(m_cols, m_rows);
    }
    emit terminalChanged();
    update();
}

void TerminalView::onTerminalChanged()
{
    // While the operator reads the scrollback, new output must not move
    // what is on screen: the offset grows with the lines that arrive.
    const int total = m_term ? m_term->totalLines() : 0;
    if (m_scroll > 0 && total > m_lastTotal) m_scroll = qMin(m_scroll + (total - m_lastTotal), scrollMax());
    m_lastTotal = total;
    emit scrollChanged();
    update();
}

void TerminalView::setFontSize(int px)
{
    px = qBound(6, px, 48);
    if (px == m_fontSize) return;
    m_fontSize = px;
    updateMetrics();
    emit metricsChanged();
}

void TerminalView::setForeground(const QColor &c) { m_fg = c; emit coloursChanged(); update(); }
void TerminalView::setBackground(const QColor &c) { m_bg = c; setFillColor(c); emit coloursChanged(); update(); }
void TerminalView::setCursorColor(const QColor &c) { m_cursor = c; emit coloursChanged(); update(); }
void TerminalView::setSelectionColor(const QColor &c) { m_selection = c; emit coloursChanged(); update(); }
void TerminalView::setLightTheme(bool on) { m_light = on; emit coloursChanged(); update(); }
void TerminalView::setMonochrome(bool on) { m_mono = on; emit coloursChanged(); update(); }

void TerminalView::setInputEnabled(bool on)
{
    if (on == m_inputEnabled) return;
    m_inputEnabled = on;
    setFlag(ItemAcceptsInputMethod, on);
    emit inputEnabledChanged();
}

void TerminalView::updateMetrics()
{
    m_font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    m_font.setPixelSize(m_fontSize);
    m_font.setStyleHint(QFont::Monospace);
    m_font.setFixedPitch(true);
    m_font.setKerning(false);
    m_bold = m_font;
    m_bold.setBold(true);
    const QFontMetricsF fm(m_font);
    m_cw = qMax<qreal>(1.0, fm.horizontalAdvance(QLatin1Char('M')));
    m_ch = qMax<qreal>(1.0, qCeil(fm.height()));
    m_ascent = fm.ascent();
    updateGrid();
    update();
}

void TerminalView::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) updateGrid();
}

void TerminalView::updateGrid()
{
    const int cols = qMax(10, int((width() - 4) / m_cw));
    const int rows = qMax(2, int((height() - 2) / m_ch));
    if (width() <= 0 || height() <= 0) return;
    if (cols == m_cols && rows == m_rows) return;
    m_cols = cols;
    m_rows = rows;
    if (m_term) m_term->resize(cols, rows);
    emit gridChanged();
    update();
}

int TerminalView::scrollMax() const
{
    return m_term ? m_term->scrollbackSize() : 0;
}

void TerminalView::setScrollOffset(int lines)
{
    lines = qBound(0, lines, scrollMax());
    if (lines == m_scroll) return;
    m_scroll = lines;
    emit scrollChanged();
    update();
}

QColor TerminalView::colour(quint32 c, bool fg, quint16 attr) const
{
    if (c == TerminalEmulator::DefaultFg) return m_fg;
    if (c == TerminalEmulator::DefaultBg) return m_bg;
    if (m_mono) return fg ? m_fg : m_bg;
    if (c & TerminalEmulator::TrueColor) return QColor::fromRgb(c & 0xffffff);
    int i = int(c & 0xff);
    // Bold with a basic colour: the bright one, as xterm does.
    if (fg && (attr & TerminalEmulator::Bold) && i < 8) i += 8;
    return m_light ? xtermOnLight(i) : xterm(i);
}

bool TerminalView::selected(int line, int col) const
{
    if (m_selStart == m_selEnd) return false;
    QPoint a = m_selStart, b = m_selEnd;
    if (b.y() < a.y() || (b.y() == a.y() && b.x() < a.x())) std::swap(a, b);
    if (line < a.y() || line > b.y()) return false;
    if (line == a.y() && col < a.x()) return false;
    if (line == b.y() && col >= b.x()) return false;
    return true;
}

void TerminalView::paint(QPainter *p)
{
    p->fillRect(QRectF(0, 0, width(), height()), m_bg);
    if (!m_term) return;
    const int total = m_term->totalLines();
    const int first = total - m_rows - m_scroll;
    const qreal x0 = 2;
    const qreal y0 = 1;

    for (int row = 0; row < m_rows; ++row) {
        const int index = first + row;
        if (index < 0) continue;
        const TerminalEmulator::Line &line = m_term->lineAt(index);
        const qreal y = y0 + row * m_ch;
        int col = 0;
        const int n = qMin(int(line.size()), m_cols);
        while (col < n) {
            const TerminalEmulator::Cell &c0 = line[col];
            const bool sel0 = selected(index, col);
            int end = col + 1;
            while (end < n && line[end].fg == c0.fg && line[end].bg == c0.bg && line[end].attr == c0.attr
                   && selected(index, end) == sel0) {
                ++end;
            }
            QColor fg = colour(c0.fg, true, c0.attr);
            QColor bg = colour(c0.bg, false, c0.attr);
            if (c0.attr & TerminalEmulator::Inverse) std::swap(fg, bg);
            if (sel0) bg = m_selection;
            if (c0.attr & TerminalEmulator::Dim) fg.setAlphaF(0.6);
            if (c0.attr & TerminalEmulator::Hidden) fg = bg;
            const QRectF rect(x0 + col * m_cw, y, (end - col) * m_cw, m_ch);
            if (bg != m_bg) p->fillRect(rect, bg);

            QString text;
            text.reserve(end - col);
            bool blank = true;
            for (int i = col; i < end; ++i) {
                const char32_t ch = line[i].ch;
                if (ch != U' ') blank = false;
                text += QString::fromUcs4(&ch, 1);
            }
            if (!blank) {
                QFont f = (c0.attr & TerminalEmulator::Bold) ? m_bold : m_font;
                f.setItalic(c0.attr & TerminalEmulator::Italic);
                f.setUnderline(c0.attr & TerminalEmulator::Underline);
                f.setStrikeOut(c0.attr & TerminalEmulator::Strike);
                p->setFont(f);
                p->setPen(fg);
                // One cell per character, whatever the font's own advance.
                if (text.size() == end - col) {
                    for (int i = 0; i < text.size(); ++i) {
                        if (text.at(i) == QLatin1Char(' ')) continue;
                        p->drawText(QPointF(x0 + (col + i) * m_cw, y + m_ascent), QString(text.at(i)));
                    }
                } else {
                    p->drawText(QPointF(rect.x(), y + m_ascent), text);
                }
            }
            col = end;
        }
    }

    // The cursor: a block, hollow when the view does not have the keyboard.
    if (m_scroll == 0 && m_term->cursorVisible()) {
        const int cx = qMin(m_term->cursorX(), m_cols - 1);
        const int cy = m_term->cursorY();
        if (cy >= 0 && cy < m_rows) {
            const QRectF r(x0 + cx * m_cw, y0 + cy * m_ch, m_cw, m_ch);
            if (hasActiveFocus() && m_inputEnabled) {
                QColor c = m_cursor;
                c.setAlphaF(0.75);
                p->fillRect(r, c);
                const TerminalEmulator::Line &line = m_term->lineAt(m_term->scrollbackSize() + cy);
                if (cx < line.size() && line[cx].ch != U' ') {
                    p->setFont(m_font);
                    p->setPen(m_bg);
                    const char32_t ch = line[cx].ch;
                    p->drawText(QPointF(r.x(), r.y() + m_ascent), QString::fromUcs4(&ch, 1));
                }
            } else {
                p->setPen(QPen(m_cursor, 1));
                p->drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
            }
        }
    }
}

QPoint TerminalView::cellAt(const QPointF &pos) const
{
    const int col = qBound(0, int((pos.x() - 2) / m_cw + 0.5), m_cols);
    const int row = qBound(0, int((pos.y() - 1) / m_ch), m_rows - 1);
    const int total = m_term ? m_term->totalLines() : m_rows;
    return QPoint(col, total - m_rows - m_scroll + row);
}


// ---- Keyboard -------------------------------------------------------------------------

void TerminalView::keyPressEvent(QKeyEvent *e)
{
    if (!m_term || !m_inputEnabled) {
        QQuickPaintedItem::keyPressEvent(e);
        return;
    }
    const auto mods = e->modifiers();
    const bool ctrlShift = (mods & Qt::ControlModifier) && (mods & Qt::ShiftModifier);
    if (ctrlShift && e->key() == Qt::Key_C) { copySelection(); return; }
    if (ctrlShift && e->key() == Qt::Key_V) { paste(); return; }
    if ((mods & Qt::ShiftModifier) && e->key() == Qt::Key_PageUp) { setScrollOffset(m_scroll + m_rows / 2); return; }
    if ((mods & Qt::ShiftModifier) && e->key() == Qt::Key_PageDown) { setScrollOffset(m_scroll - m_rows / 2); return; }

    Qt::KeyboardModifiers m = mods;
    if (m_ctrlLatched) {
        m |= Qt::ControlModifier;
        m_ctrlLatched = false;
    }
    QByteArray bytes = m_term->encodeKey(e->key(), m, e->text());
    if (m_ctrlLatched == false && (m & Qt::ControlModifier) && bytes.isEmpty() && e->text().size() == 1) {
        const QChar c = e->text().at(0).toLower();
        if (c >= QLatin1Char('a') && c <= QLatin1Char('z')) bytes = QByteArray(1, char(c.unicode() - 'a' + 1));
    }
    if (bytes.isEmpty()) {
        QQuickPaintedItem::keyPressEvent(e);
        return;
    }
    clearSelection();
    setScrollOffset(0);
    emit keyInput(bytes);
    e->accept();
}

void TerminalView::inputMethodEvent(QInputMethodEvent *e)
{
    if (!m_term || !m_inputEnabled) {
        e->ignore();
        return;
    }
    const QString text = e->commitString();
    if (!text.isEmpty()) {
        QByteArray bytes;
        if (m_ctrlLatched && text.size() == 1) {
            const QChar c = text.at(0).toLower();
            if (c >= QLatin1Char('a') && c <= QLatin1Char('z')) bytes = QByteArray(1, char(c.unicode() - 'a' + 1));
            m_ctrlLatched = false;
        }
        if (bytes.isEmpty()) {
            QString t = text;
            t.replace(QLatin1Char('\n'), QLatin1Char('\r'));
            bytes = t.toUtf8();
        }
        setScrollOffset(0);
        emit keyInput(bytes);
    }
    e->accept();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery q) const
{
    switch (q) {
    case Qt::ImEnabled:
        return m_inputEnabled;
    case Qt::ImHints:
        return int(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase | Qt::ImhPreferLatin | Qt::ImhSensitiveData);
    case Qt::ImCursorRectangle:
        if (m_term) return QRectF(2 + m_term->cursorX() * m_cw, 1 + m_term->cursorY() * m_ch, m_cw, m_ch);
        return QRectF();
    case Qt::ImSurroundingText:
        return QString();
    case Qt::ImCursorPosition:
    case Qt::ImAnchorPosition:
        return 0;
    default:
        return QQuickPaintedItem::inputMethodQuery(q);
    }
}

void TerminalView::sendSpecial(const QString &name, bool ctrl)
{
    if (!m_term) return;
    static const QHash<QString, int> keys = {
        {QStringLiteral("esc"), Qt::Key_Escape}, {QStringLiteral("tab"), Qt::Key_Tab},
        {QStringLiteral("up"), Qt::Key_Up}, {QStringLiteral("down"), Qt::Key_Down},
        {QStringLiteral("left"), Qt::Key_Left}, {QStringLiteral("right"), Qt::Key_Right},
        {QStringLiteral("home"), Qt::Key_Home}, {QStringLiteral("end"), Qt::Key_End},
        {QStringLiteral("pgup"), Qt::Key_PageUp}, {QStringLiteral("pgdn"), Qt::Key_PageDown},
        {QStringLiteral("enter"), Qt::Key_Return}, {QStringLiteral("backspace"), Qt::Key_Backspace},
        {QStringLiteral("delete"), Qt::Key_Delete},
        {QStringLiteral("f1"), Qt::Key_F1}, {QStringLiteral("f2"), Qt::Key_F2}, {QStringLiteral("f3"), Qt::Key_F3},
        {QStringLiteral("f4"), Qt::Key_F4}, {QStringLiteral("f5"), Qt::Key_F5}, {QStringLiteral("f10"), Qt::Key_F10}};
    if (name == QLatin1String("ctrl")) {
        m_ctrlLatched = !m_ctrlLatched;
        return;
    }
    if (name.startsWith(QLatin1String("ctrl-")) && name.size() == 6) {
        const char c = name.at(5).toLower().toLatin1();
        if (c >= 'a' && c <= 'z') emit keyInput(QByteArray(1, char(c - 'a' + 1)));
        return;
    }
    QByteArray bytes;
    if (keys.contains(name)) {
        bytes = m_term->encodeKey(keys.value(name), ctrl || m_ctrlLatched ? Qt::ControlModifier : Qt::NoModifier, QString());
    } else {
        bytes = name.toUtf8();     // a character: | ~ / -
    }
    m_ctrlLatched = false;
    if (!bytes.isEmpty()) {
        setScrollOffset(0);
        emit keyInput(bytes);
    }
}


// ---- Selection and clipboard -------------------------------------------------------------

QString TerminalView::selectedText() const
{
    if (!m_term || !hasSelection()) return QString();
    QPoint a = m_selStart, b = m_selEnd;
    if (b.y() < a.y() || (b.y() == a.y() && b.x() < a.x())) std::swap(a, b);
    QStringList lines;
    for (int y = a.y(); y <= b.y(); ++y) {
        const int from = (y == a.y()) ? a.x() : 0;
        const int to = (y == b.y()) ? b.x() : -1;
        lines << m_term->lineText(y, from, to);
    }
    return lines.join(QLatin1Char('\n'));
}

void TerminalView::copySelection()
{
    const QString t = selectedText();
    if (!t.isEmpty()) QGuiApplication::clipboard()->setText(t);
}

void TerminalView::paste()
{
    if (!m_term || !m_inputEnabled) return;
    const QString t = QGuiApplication::clipboard()->text();
    if (!t.isEmpty()) emit keyInput(m_term->encodePaste(t));
}

void TerminalView::selectAll()
{
    if (!m_term) return;
    m_selStart = QPoint(0, 0);
    m_selEnd = QPoint(m_cols, m_term->totalLines() - 1);
    emit selectionChanged();
    update();
}

void TerminalView::clearSelection()
{
    if (!hasSelection()) return;
    m_selStart = m_selEnd = QPoint();
    emit selectionChanged();
    update();
}


// ---- Mouse and touch -----------------------------------------------------------------------

void TerminalView::mousePressEvent(QMouseEvent *e)
{
    forceActiveFocus(Qt::MouseFocusReason);
    if (e->button() == Qt::MiddleButton) {
        paste();
        return;
    }
    if (e->button() != Qt::LeftButton) {
        e->ignore();
        return;
    }
    m_selStart = m_selEnd = cellAt(e->position());
    m_selecting = true;
    emit selectionChanged();
    update();
}

void TerminalView::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_selecting) return;
    // Dragging past the edges scrolls.
    if (e->position().y() < 0) setScrollOffset(m_scroll + 1);
    else if (e->position().y() > height()) setScrollOffset(m_scroll - 1);
    m_selEnd = cellAt(e->position());
    emit selectionChanged();
    update();
}

void TerminalView::mouseReleaseEvent(QMouseEvent *)
{
    m_selecting = false;
    // Select-to-copy, as X terminals do, into the selection clipboard
    // where there is one.
    if (hasSelection() && QGuiApplication::clipboard()->supportsSelection()) {
        QGuiApplication::clipboard()->setText(selectedText(), QClipboard::Selection);
    }
}

void TerminalView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (!m_term) return;
    const QPoint c = cellAt(e->position());
    const TerminalEmulator::Line &line = m_term->lineAt(c.y());
    auto isWord = [&line](int x) {
        if (x < 0 || x >= line.size()) return false;
        const char32_t ch = line[x].ch;
        return ch != U' ' && ch != U'"' && ch != U'\'' && ch != U'(' && ch != U')' && ch != U'<' && ch != U'>';
    };
    int a = qMin(c.x(), int(line.size()) - 1), b = a;
    while (isWord(a - 1)) --a;
    while (isWord(b)) ++b;
    m_selStart = QPoint(a, c.y());
    m_selEnd = QPoint(b, c.y());
    m_selecting = false;
    emit selectionChanged();
    update();
}

void TerminalView::wheelEvent(QWheelEvent *e)
{
    const int steps = e->angleDelta().y() / 40;
    if (steps != 0) setScrollOffset(m_scroll + steps);
    e->accept();
}

void TerminalView::touchEvent(QTouchEvent *e)
{
    // One finger drags the scrollback; a tap gives the view the keyboard.
    if (e->points().isEmpty()) return;
    const QEventPoint &pt = e->points().first();
    switch (e->type()) {
    case QEvent::TouchBegin:
        m_touchY = pt.position().y();
        m_touchAccum = 0;
        m_touchMoved = 0;
        e->accept();
        break;
    case QEvent::TouchUpdate: {
        m_touchAccum += pt.position().y() - m_touchY;
        m_touchMoved += qAbs(pt.position().y() - m_touchY);
        m_touchY = pt.position().y();
        const int lines = int(m_touchAccum / m_ch);
        if (lines != 0) {
            setScrollOffset(m_scroll + lines);
            m_touchAccum -= lines * m_ch;
        }
        e->accept();
        break;
    }
    case QEvent::TouchEnd:
        if (m_touchMoved < m_ch && m_inputEnabled) {
            forceActiveFocus(Qt::MouseFocusReason);
            QGuiApplication::inputMethod()->show();
        }
        e->accept();
        break;
    default:
        e->ignore();
        break;
    }
}
