/*
 * LogModel.h - the log page: session, server and modem lines, newest last.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QVector>

class LogModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Roles { TimeRole = Qt::UserRole + 1, LevelRole, SourceRole, TextRole };

    explicit LogModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    // level: info, ok, warn, error, tx, rx; source: session, server, modem
    void add(const QString &source, const QString &level, const QString &text);
    int count() const { return int(m_lines.size()); }

    Q_INVOKABLE void clear();
    Q_INVOKABLE QString text() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();

private:
    struct Entry
    {
        QDateTime time;
        QString level;
        QString source;
        QString text;
    };
    QVector<Entry> m_lines;
    static constexpr int MaxLines = 3000;
};
