/*
 * KnownServers.h - host keys of the RadioSSH servers this station has met.
 *
 * Trust on first use, as with SSH: the first time, the operator compares
 * the fingerprint (on the air, by phone) and accepts it; afterwards a
 * different key stops the login before anything is sent.  One line per
 * server: "<callsign or host:port> rsh-ed25519 <base64>".
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

class KnownServers
{
public:
    explicit KnownServers(const QString &path);

    QByteArray lookup(const QString &identity) const;
    bool add(const QString &identity, const QByteArray &publicKey, QString *error = nullptr);
    bool remove(const QString &identity, QString *error = nullptr);
    QList<QPair<QString, QByteArray>> entries() const;

private:
    bool write(const QList<QPair<QString, QByteArray>> &entries, QString *error) const;
    QString m_path;
};
