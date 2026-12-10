/*
 * Crypto.cpp - signatures and password proofs for the RadioSSH protocol.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Crypto.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStringList>

extern "C" {
#include "monocypher.h"
#include "monocypher-ed25519.h"
}

namespace crypto {

namespace {
const QString PublicTag = QStringLiteral("rsh-ed25519");
const QString SecretTag = QStringLiteral("rsh-ed25519-secret");

const uchar *u(const QByteArray &b) { return reinterpret_cast<const uchar *>(b.constData()); }
uchar *u(QByteArray &b) { return reinterpret_cast<uchar *>(b.data()); }

// Length-prefixed concatenation: no two different field lists give the
// same bytes.
void field(QByteArray &out, const QByteArray &f)
{
    const int n = int(f.size());
    out.append(char((n >> 8) & 0xff));
    out.append(char(n & 0xff));
    out.append(f);
}
} // namespace

QByteArray randomBytes(int n)
{
    QByteArray out(n, Qt::Uninitialized);
    // QRandomGenerator::system() is the operating system's secure source
    // (getrandom, RtlGenRandom, /dev/urandom).
    for (int i = 0; i < n; ++i) out[i] = char(QRandomGenerator::system()->generate() & 0xff);
    return out;
}

QByteArray sha256(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

QByteArray hmacSha256(const QByteArray &key, const QByteArray &message)
{
    return QMessageAuthenticationCode::hash(message, key, QCryptographicHash::Sha256);
}

bool constantTimeEqual(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size()) return false;
    quint8 diff = 0;
    for (int i = 0; i < a.size(); ++i) diff |= quint8(a.at(i) ^ b.at(i));
    return diff == 0;
}


// ---- Ed25519 ------------------------------------------------------------------------------

KeyPair keyPairFromSeed(const QByteArray &seedIn)
{
    KeyPair k;
    if (seedIn.size() != 32) return k;
    QByteArray seed = seedIn;              // Monocypher wipes the seed it is given
    QByteArray secret(64, '\0');
    QByteArray pub(32, '\0');
    crypto_ed25519_key_pair(u(secret), u(pub), u(seed));
    crypto_wipe(u(secret), 64);
    k.seed = seedIn;
    k.publicKey = pub;
    return k;
}

KeyPair generateKeyPair()
{
    return keyPairFromSeed(randomBytes(32));
}

QByteArray sign(const KeyPair &key, const QByteArray &message)
{
    if (!key.isValid()) return QByteArray();
    QByteArray secret = key.seed + key.publicKey;   // Monocypher's 64-byte secret key
    QByteArray sig(64, '\0');
    crypto_ed25519_sign(u(sig), u(secret), u(message), size_t(message.size()));
    crypto_wipe(u(secret), 64);
    return sig;
}

bool verify(const QByteArray &publicKey, const QByteArray &message, const QByteArray &signature)
{
    if (publicKey.size() != 32 || signature.size() != 64) return false;
    return crypto_ed25519_check(u(signature), u(publicKey), u(message), size_t(message.size())) == 0;
}

QString fingerprint(const QByteArray &publicKey)
{
    QByteArray b64 = sha256(publicKey).toBase64();
    while (b64.endsWith('=')) b64.chop(1);
    return QStringLiteral("SHA256:") + QString::fromLatin1(b64);
}

QString publicKeyLine(const QByteArray &publicKey, const QString &comment)
{
    QString line = PublicTag + QLatin1Char(' ') + QString::fromLatin1(publicKey.toBase64());
    if (!comment.trimmed().isEmpty()) line += QLatin1Char(' ') + comment.trimmed();
    return line;
}

bool parsePublicKeyLine(const QString &line, QByteArray *publicKey, QString *comment)
{
    const QStringList parts = line.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() < 2 || parts.at(0) != PublicTag) return false;
    const QByteArray key = QByteArray::fromBase64(parts.at(1).toLatin1());
    if (key.size() != 32) return false;
    if (publicKey) *publicKey = key;
    if (comment) *comment = parts.mid(2).join(QLatin1Char(' '));
    return true;
}

bool saveKeyPair(const QString &path, const KeyPair &key, const QString &comment, QString *error)
{
    if (!key.isValid()) {
        if (error) *error = QStringLiteral("Invalid key");
        return false;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = f.errorString();
        return false;
    }
    QString line = SecretTag + QLatin1Char(' ') + QString::fromLatin1(key.seed.toBase64());
    if (!comment.trimmed().isEmpty()) line += QLatin1Char(' ') + comment.trimmed();
    f.write(line.toUtf8() + '\n');
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

KeyPair loadKeyPair(const QString &path, QString *comment, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = f.errorString();
        return KeyPair();
    }
    const QStringList parts = QString::fromUtf8(f.readAll()).trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() < 2 || parts.at(0) != SecretTag) {
        if (error) *error = QStringLiteral("%1 is not a RadioSSH key file").arg(path);
        return KeyPair();
    }
    const KeyPair k = keyPairFromSeed(QByteArray::fromBase64(parts.at(1).toLatin1()));
    if (!k.isValid() && error) *error = QStringLiteral("%1 holds a damaged key").arg(path);
    if (comment) *comment = parts.mid(2).join(QLatin1Char(' '));
    return k;
}

KeyPair loadOrCreateKeyPair(const QString &path, const QString &comment, QString *error)
{
    if (QFileInfo::exists(path)) return loadKeyPair(path, nullptr, error);
    const KeyPair k = generateKeyPair();
    if (!saveKeyPair(path, k, comment, error)) return KeyPair();
    return k;
}


// ---- Signed messages ------------------------------------------------------------------

QByteArray hostMessage(const QString &clientCall, const QString &serverCall,
                       const QByteArray &clientNonce, const QByteArray &serverNonce,
                       const QByteArray &hostKey)
{
    QByteArray m("RSH1-HOST");
    field(m, clientCall.toUpper().toLatin1());
    field(m, serverCall.toUpper().toLatin1());
    field(m, clientNonce);
    field(m, serverNonce);
    field(m, hostKey);
    return m;
}

QByteArray authMessage(quint8 method, const QString &clientCall, const QString &serverCall,
                       const QString &user, const QByteArray &clientNonce,
                       const QByteArray &serverNonce, const QByteArray &hostKey)
{
    QByteArray m("RSH1-AUTH");
    m.append(char(method));
    field(m, clientCall.toUpper().toLatin1());
    field(m, serverCall.toUpper().toLatin1());
    field(m, user.toUtf8());
    field(m, clientNonce);
    field(m, serverNonce);
    field(m, hostKey);
    return m;
}


// ---- SCRAM-SHA-256 ------------------------------------------------------------------------

namespace {
QByteArray saltedPassword(const QString &password, const QByteArray &salt, quint32 iterations)
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, password.toUtf8(), salt,
                                              int(iterations), 32);
}

QByteArray xorBytes(const QByteArray &a, const QByteArray &b)
{
    QByteArray out(a.size(), '\0');
    for (int i = 0; i < a.size() && i < b.size(); ++i) out[i] = char(a.at(i) ^ b.at(i));
    return out;
}
} // namespace

PasswordVerifier makeVerifier(const QString &password, quint32 iterations)
{
    PasswordVerifier v;
    v.salt = randomBytes(16);
    v.iterations = iterations;
    const QByteArray salted = saltedPassword(password, v.salt, iterations);
    const QByteArray clientKey = hmacSha256(salted, "Client Key");
    v.storedKey = sha256(clientKey);
    v.serverKey = hmacSha256(salted, "Server Key");
    return v;
}

QByteArray passwordProof(const QString &password, const QByteArray &salt, quint32 iterations,
                         const QByteArray &authMessage)
{
    const QByteArray salted = saltedPassword(password, salt, iterations);
    const QByteArray clientKey = hmacSha256(salted, "Client Key");
    const QByteArray storedKey = sha256(clientKey);
    const QByteArray clientSignature = hmacSha256(storedKey, authMessage);
    return xorBytes(clientKey, clientSignature);
}

bool checkPasswordProof(const PasswordVerifier &v, const QByteArray &authMessage, const QByteArray &proof)
{
    if (!v.isValid() || proof.size() != 32) return false;
    const QByteArray clientSignature = hmacSha256(v.storedKey, authMessage);
    const QByteArray clientKey = xorBytes(proof, clientSignature);
    return constantTimeEqual(sha256(clientKey), v.storedKey);
}

} // namespace crypto
