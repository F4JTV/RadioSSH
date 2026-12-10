/*
 * LogModel.cpp - the log page.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "LogModel.h"

void LogModel::add(const QString &source, const QString &level, const QString &text)
{
    if (text.trimmed().isEmpty()) return;
    if (m_lines.size() >= MaxLines) {
        const int drop = MaxLines / 10;
        beginRemoveRows(QModelIndex(), 0, drop - 1);
        m_lines.remove(0, drop);
        endRemoveRows();
    }
    beginInsertRows(QModelIndex(), int(m_lines.size()), int(m_lines.size()));
    m_lines.append({QDateTime::currentDateTime(), level, source, text});
    endInsertRows();
    emit countChanged();
}

void LogModel::clear()
{
    beginResetModel();
    m_lines.clear();
    endResetModel();
    emit countChanged();
}

QString LogModel::text() const
{
    QString out;
    for (const Entry &e : m_lines) {
        out += e.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) + QLatin1Char(' ')
               + e.source.leftJustified(7) + QLatin1Char(' ') + e.text + QLatin1Char('\n');
    }
    return out;
}

int LogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_lines.size());
}

QVariant LogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_lines.size()) return QVariant();
    const Entry &e = m_lines.at(index.row());
    switch (role) {
    case TimeRole: return e.time.toString(QStringLiteral("HH:mm:ss"));
    case LevelRole: return e.level;
    case SourceRole: return e.source;
    case TextRole:
    case Qt::DisplayRole: return e.text;
    default: return QVariant();
    }
}

QHash<int, QByteArray> LogModel::roleNames() const
{
    return {{TimeRole, "time"}, {LevelRole, "level"}, {SourceRole, "source"}, {TextRole, "text"}};
}
