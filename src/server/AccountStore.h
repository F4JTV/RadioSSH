/*
 * AccountStore.h - who may open a shell on this server.
 *
 * accounts.json in the settings folder, readable by its owner only.  An
 * account has a name (what the client gives as user), the callsigns allowed
 * to use it, a password verifier (never the password), public keys, and
 * what to run: the system user the shell runs as when the server is root,
 * the shell program, the start directory.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Crypto.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

struct Account
{
    QString name;
    bool enabled = true;
    QStringList callsigns;          // patterns, see callsign::matches(); empty = nobody
    crypto::PasswordVerifier password;
    QStringList keys;               // "rsh-ed25519 <base64> <comment>" lines
    QString systemUser;             // Unix, server running as root
    QString shell;                  // empty: the default shell
    QString workingDirectory;

    bool hasPassword() const { return password.isValid(); }
    bool hasKey(const QByteArray &publicKey) const;
    QJsonObject toJson() const;
    static Account fromJson(const QJsonObject &o);
};

class AccountStore
{
public:
    explicit AccountStore(const QString &path = QString());

    QString path() const { return m_path; }
    bool load(QString *error = nullptr);
    bool save(QString *error = nullptr) const;

    QList<Account> accounts() const { return m_accounts; }
    const Account *find(const QString &name) const;
    bool contains(const QString &name) const { return find(name) != nullptr; }

    // Insert or replace by name; the password and keys of an existing
    // account are kept when the new one has none (editing other fields).
    void upsert(const Account &account);
    bool remove(const QString &name);
    bool setPassword(const QString &name, const QString &password);
    bool clearPassword(const QString &name);
    bool addKey(const QString &name, const QString &keyLine, QString *error = nullptr);
    bool removeKey(const QString &name, int index);

    static QString defaultPath();
    static bool isValidName(const QString &name);

private:
    QString m_path;
    QList<Account> m_accounts;
};
