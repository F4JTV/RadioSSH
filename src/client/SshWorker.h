/*
 * SshWorker.h - a real SSH client session (libssh) for the SSH mode.
 *
 * libssh wants a socket, so the session connects to a loopback port that
 * ClientSession opens and bridges onto the radio: the SSH byte stream
 * crosses the air untouched, the server relays it to its sshd.  libssh is
 * blocking, so the worker runs on a thread of its own; every call into it
 * from the GUI thread is thread-safe.
 *
 * Built only with libssh (RADIOSSH_HAVE_LIBSSH); without it, available()
 * is false and the SSH mode is refused with a message.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QThread>
#include <QWaitCondition>
#include <atomic>

class SshWorker : public QThread
{
    Q_OBJECT

public:
    struct Params
    {
        quint16 port = 0;            // the loopback bridge
        QString user;
        QString password;            // password and keyboard-interactive
        QString keyFile;             // an OpenSSH private key, for public key auth
        QString keyPassphrase;
        QString knownHostsFile;
        QString hostIdentity;        // what the known_hosts entry is about (callsign or host)
        QString term = QStringLiteral("xterm-256color");
        int cols = 80;
        int rows = 24;
    };

    // 0 reject, 1 accept this time, 2 accept and remember.
    enum HostKeyAnswer { Reject = 0, AcceptOnce = 1, AcceptSave = 2 };

    explicit SshWorker(const Params &params, QObject *parent = nullptr);
    ~SshWorker() override;

    static bool available();
    static QString libraryVersion();
    // Initialise libssh once per process (main()).
    static void globalInit();
    static void globalCleanup();
    // Create an Ed25519 key pair in OpenSSH format; returns the public line.
    static QString generateKey(const QString &privatePath, QString *error);
    static QString publicKeyOf(const QString &privatePath, QString *error);

    // Thread-safe.
    void write(const QByteArray &data);
    void resize(int cols, int rows);
    void answerHostKey(int answer);
    void requestStop();

signals:
    void output(const QByteArray &data);
    void status(const QString &text);
    // The server's key is not known (changed = false) or differs from the
    // one known (changed = true).  answerHostKey() must follow.
    void hostKeyQuestion(const QString &fingerprint, const QString &keyType, bool changed);
    void ready();                    // authenticated, shell open
    void ended(const QString &reason, int exitStatus);

protected:
    void run() override;

private:
    Params m_p;
    QMutex m_mutex;
    QWaitCondition m_answered;
    int m_answer = -1;
    QByteArray m_pending;
    int m_newCols = 0;
    int m_newRows = 0;
    std::atomic<bool> m_stop{false};
};
