/*
 * Crypto.h - signatures and password proofs for the RadioSSH protocol.
 *
 * Authentication only: nothing here hides the content of a session.
 *
 *   Ed25519 (Monocypher, RFC 8032) for the client keys and the server's host
 *   key.  A station proves it holds a key by signing a message that binds
 *   both nonces, both callsigns and the user name, so a signature recorded
 *   off the air is worthless for any other session.
 *
 *   Passwords are never sent, not even hashed: the client proves it knows
 *   the password with the SCRAM construction (RFC 5802) over SHA-256 and
 *   PBKDF2, and the server stores only the verifier (StoredKey, ServerKey).
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace crypto {

// Bytes from the operating system's secure random source.
QByteArray randomBytes(int n);

QByteArray sha256(const QByteArray &data);
QByteArray hmacSha256(const QByteArray &key, const QByteArray &message);
bool constantTimeEqual(const QByteArray &a, const QByteArray &b);

// ---- Ed25519 ----------------------------------------------------------------------

struct KeyPair
{
    QByteArray seed;        // 32 bytes, the secret
    QByteArray publicKey;   // 32 bytes
    bool isValid() const { return seed.size() == 32 && publicKey.size() == 32; }
};

KeyPair generateKeyPair();
KeyPair keyPairFromSeed(const QByteArray &seed);
QByteArray sign(const KeyPair &key, const QByteArray &message);           // 64 bytes
bool verify(const QByteArray &publicKey, const QByteArray &message, const QByteArray &signature);

// "SHA256:<base64>", the form OpenSSH uses, so two people can compare it
// over the air or on the phone.
QString fingerprint(const QByteArray &publicKey);

// One line of text for a public key: "rsh-ed25519 <base64> <comment>".
QString publicKeyLine(const QByteArray &publicKey, const QString &comment);
bool parsePublicKeyLine(const QString &line, QByteArray *publicKey, QString *comment = nullptr);

// The secret key file: one line "rsh-ed25519-secret <base64 seed> <comment>",
// written readable by its owner only.
bool saveKeyPair(const QString &path, const KeyPair &key, const QString &comment, QString *error = nullptr);
KeyPair loadKeyPair(const QString &path, QString *comment = nullptr, QString *error = nullptr);
// Load, or create and save when the file does not exist.
KeyPair loadOrCreateKeyPair(const QString &path, const QString &comment, QString *error = nullptr);

// ---- Messages that get signed ------------------------------------------------------

// What the server signs in CHALLENGE, to prove it holds its host key before
// the client reveals anything.
QByteArray hostMessage(const QString &clientCall, const QString &serverCall,
                       const QByteArray &clientNonce, const QByteArray &serverNonce,
                       const QByteArray &hostKey);

// What the client signs (key) or proves (password) in AUTH.
QByteArray authMessage(quint8 method, const QString &clientCall, const QString &serverCall,
                       const QString &user, const QByteArray &clientNonce,
                       const QByteArray &serverNonce, const QByteArray &hostKey);

// ---- Password (SCRAM-SHA-256) ------------------------------------------------------

constexpr quint32 DefaultIterations = 20000;

struct PasswordVerifier
{
    QByteArray salt;
    quint32 iterations = 0;
    QByteArray storedKey;   // SHA256(ClientKey)
    QByteArray serverKey;   // HMAC(SaltedPassword, "Server Key")
    bool isValid() const { return salt.size() >= 8 && iterations > 0 && storedKey.size() == 32; }
};

PasswordVerifier makeVerifier(const QString &password, quint32 iterations = DefaultIterations);
// Client side: the 32-byte proof sent in AUTH.
QByteArray passwordProof(const QString &password, const QByteArray &salt, quint32 iterations,
                         const QByteArray &authMessage);
// Server side.
bool checkPasswordProof(const PasswordVerifier &v, const QByteArray &authMessage, const QByteArray &proof);

} // namespace crypto
