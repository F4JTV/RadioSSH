/*
 * AccountStore.cpp - who may open a shell on this server.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AccountStore.h"
#include "RadioConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

bool Account::hasKey(const QByteArray &publicKey) const
{
    for (const QString &line : keys) {
        QByteArray k;
        if (crypto::parsePublicKeyLine(line, &k) && crypto::constantTimeEqual(k, publicKey)) return true;
    }
    return false;
}

QJsonObject Account::toJson() const
{
    QJsonObject o;
    o[QStringLiteral("name")] = name;
    o[QStringLiteral("enabled")] = enabled;
    o[QStringLiteral("callsigns")] = QJsonArray::fromStringList(callsigns);
    if (password.isValid()) {
        o[QStringLiteral("password")] = QJsonObject{
            {QStringLiteral("salt"), QString::fromLatin1(password.salt.toBase64())},
            {QStringLiteral("iterations"), qint64(password.iterations)},
            {QStringLiteral("stored_key"), QString::fromLatin1(password.storedKey.toBase64())},
            {QStringLiteral("server_key"), QString::fromLatin1(password.serverKey.toBase64())}};
    }
    o[QStringLiteral("keys")] = QJsonArray::fromStringList(keys);
    o[QStringLiteral("system_user")] = systemUser;
    o[QStringLiteral("shell")] = shell;
    o[QStringLiteral("working_directory")] = workingDirectory;
    return o;
}

Account Account::fromJson(const QJsonObject &o)
{
    Account a;
    a.name = o.value(QStringLiteral("name")).toString().trimmed();
    a.enabled = o.value(QStringLiteral("enabled")).toBool(true);
    for (const auto &v : o.value(QStringLiteral("callsigns")).toArray()) {
        const QString c = v.toString().trimmed().toUpper();
        if (!c.isEmpty()) a.callsigns << c;
    }
    const QJsonObject pw = o.value(QStringLiteral("password")).toObject();
    if (!pw.isEmpty()) {
        a.password.salt = QByteArray::fromBase64(pw.value(QStringLiteral("salt")).toString().toLatin1());
        a.password.iterations = quint32(pw.value(QStringLiteral("iterations")).toInteger());
        a.password.storedKey = QByteArray::fromBase64(pw.value(QStringLiteral("stored_key")).toString().toLatin1());
        a.password.serverKey = QByteArray::fromBase64(pw.value(QStringLiteral("server_key")).toString().toLatin1());
    }
    for (const auto &v : o.value(QStringLiteral("keys")).toArray()) {
        const QString k = v.toString().trimmed();
        if (crypto::parsePublicKeyLine(k, nullptr)) a.keys << k;
    }
    a.systemUser = o.value(QStringLiteral("system_user")).toString().trimmed();
    a.shell = o.value(QStringLiteral("shell")).toString().trimmed();
    a.workingDirectory = o.value(QStringLiteral("working_directory")).toString().trimmed();
    return a;
}


AccountStore::AccountStore(const QString &path)
    : m_path(path.isEmpty() ? defaultPath() : path)
{
}

QString AccountStore::defaultPath()
{
    return QDir(RadioConfig::configDir()).filePath(QStringLiteral("accounts.json"));
}

bool AccountStore::isValidName(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9._-]{1,32}$"));
    return re.match(name).hasMatch();
}

bool AccountStore::load(QString *error)
{
    m_accounts.clear();
    QFile f(m_path);
    if (!f.exists()) return true;
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError) {
        if (error) *error = QStringLiteral("%1: %2").arg(m_path, pe.errorString());
        return false;
    }
    for (const auto &v : doc.object().value(QStringLiteral("accounts")).toArray()) {
        const Account a = Account::fromJson(v.toObject());
        if (isValidName(a.name) && !contains(a.name)) m_accounts << a;
    }
    return true;
}

bool AccountStore::save(QString *error) const
{
    QJsonArray arr;
    for (const Account &a : m_accounts) arr.append(a.toJson());
    QJsonObject root;
    root[QStringLiteral("format")] = 1;
    root[QStringLiteral("accounts")] = arr;
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile f(m_path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    QFile::setPermissions(m_path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

const Account *AccountStore::find(const QString &name) const
{
    for (const Account &a : m_accounts) {
        if (a.name == name) return &a;
    }
    return nullptr;
}

void AccountStore::upsert(const Account &account)
{
    for (Account &a : m_accounts) {
        if (a.name == account.name) {
            const crypto::PasswordVerifier pw = a.password;
            const QStringList keys = a.keys;
            a = account;
            if (!a.password.isValid()) a.password = pw;
            if (a.keys.isEmpty()) a.keys = keys;
            return;
        }
    }
    m_accounts << account;
}

bool AccountStore::remove(const QString &name)
{
    for (int i = 0; i < m_accounts.size(); ++i) {
        if (m_accounts.at(i).name == name) {
            m_accounts.removeAt(i);
            return true;
        }
    }
    return false;
}

bool AccountStore::setPassword(const QString &name, const QString &password)
{
    for (Account &a : m_accounts) {
        if (a.name == name) {
            a.password = crypto::makeVerifier(password);
            return true;
        }
    }
    return false;
}

bool AccountStore::clearPassword(const QString &name)
{
    for (Account &a : m_accounts) {
        if (a.name == name) {
            a.password = crypto::PasswordVerifier();
            return true;
        }
    }
    return false;
}

bool AccountStore::addKey(const QString &name, const QString &keyLine, QString *error)
{
    QByteArray key;
    if (!crypto::parsePublicKeyLine(keyLine, &key)) {
        if (error) *error = QStringLiteral("Not a RadioSSH public key (rsh-ed25519 ...)");
        return false;
    }
    for (Account &a : m_accounts) {
        if (a.name == name) {
            if (a.hasKey(key)) {
                if (error) *error = QStringLiteral("This key is already there");
                return false;
            }
            a.keys << keyLine.trimmed();
            return true;
        }
    }
    if (error) *error = QStringLiteral("No account named %1").arg(name);
    return false;
}

bool AccountStore::removeKey(const QString &name, int index)
{
    for (Account &a : m_accounts) {
        if (a.name == name && index >= 0 && index < a.keys.size()) {
            a.keys.removeAt(index);
            return true;
        }
    }
    return false;
}
