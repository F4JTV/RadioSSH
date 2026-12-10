/*
 * KnownServers.cpp - host keys of the RadioSSH servers this station has met.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "KnownServers.h"
#include "Crypto.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTextStream>

KnownServers::KnownServers(const QString &path)
    : m_path(path)
{
}

QList<QPair<QString, QByteArray>> KnownServers::entries() const
{
    QList<QPair<QString, QByteArray>> out;
    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return out;
    QTextStream in(&f);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        const int space = line.indexOf(QLatin1Char(' '));
        if (space <= 0) continue;
        QByteArray key;
        if (crypto::parsePublicKeyLine(line.mid(space + 1), &key)) out.append({line.left(space), key});
    }
    return out;
}

QByteArray KnownServers::lookup(const QString &identity) const
{
    const QString id = identity.trimmed().toUpper();
    for (const auto &e : entries()) {
        if (e.first.toUpper() == id) return e.second;
    }
    return QByteArray();
}

bool KnownServers::add(const QString &identity, const QByteArray &publicKey, QString *error)
{
    auto list = entries();
    const QString id = identity.trimmed().toUpper();
    for (int i = list.size() - 1; i >= 0; --i) {
        if (list.at(i).first.toUpper() == id) list.removeAt(i);
    }
    list.append({id, publicKey});
    return write(list, error);
}

bool KnownServers::remove(const QString &identity, QString *error)
{
    auto list = entries();
    const QString id = identity.trimmed().toUpper();
    for (int i = list.size() - 1; i >= 0; --i) {
        if (list.at(i).first.toUpper() == id) list.removeAt(i);
    }
    return write(list, error);
}

bool KnownServers::write(const QList<QPair<QString, QByteArray>> &list, QString *error) const
{
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile f(m_path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write("# RadioSSH known servers: <callsign or host:port> rsh-ed25519 <key>\n");
    for (const auto &e : list) {
        f.write((e.first + QLatin1Char(' ') + crypto::publicKeyLine(e.second, QString()) + QLatin1Char('\n')).toUtf8());
    }
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}
