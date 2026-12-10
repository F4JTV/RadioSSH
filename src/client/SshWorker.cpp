/*
 * SshWorker.cpp - a real SSH client session (libssh) for the SSH mode.
 *
 * The algorithms are chosen for the radio: Curve25519 key exchange and an
 * Ed25519 host key keep the handshake to a few hundred bytes each way, and
 * the session asks for zlib compression after authentication.  Timeouts are
 * long: at 1200 baud the key exchange alone takes tens of seconds.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "SshWorker.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cstring>

#ifdef RADIOSSH_HAVE_LIBSSH
#include <libssh/callbacks.h>
#include <libssh/libssh.h>
#ifdef Q_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#endif

SshWorker::SshWorker(const Params &params, QObject *parent)
    : QThread(parent), m_p(params)
{
}

SshWorker::~SshWorker()
{
    requestStop();
    wait(5000);
}

void SshWorker::write(const QByteArray &data)
{
    QMutexLocker lock(&m_mutex);
    m_pending.append(data);
}

void SshWorker::resize(int cols, int rows)
{
    QMutexLocker lock(&m_mutex);
    m_newCols = cols;
    m_newRows = rows;
}

void SshWorker::answerHostKey(int answer)
{
    QMutexLocker lock(&m_mutex);
    m_answer = answer;
    m_answered.wakeAll();
}

void SshWorker::requestStop()
{
    m_stop = true;
    QMutexLocker lock(&m_mutex);
    if (m_answer < 0) m_answer = Reject;
    m_answered.wakeAll();
}

#ifndef RADIOSSH_HAVE_LIBSSH

bool SshWorker::available() { return false; }
QString SshWorker::libraryVersion() { return QString(); }
void SshWorker::globalInit() {}
void SshWorker::globalCleanup() {}

QString SshWorker::generateKey(const QString &, QString *error)
{
    if (error) *error = tr("This build has no SSH support (libssh)");
    return QString();
}

QString SshWorker::publicKeyOf(const QString &, QString *error)
{
    if (error) *error = tr("This build has no SSH support (libssh)");
    return QString();
}

void SshWorker::run()
{
    emit ended(tr("This build of RadioSSH has no SSH support (built without libssh)"), -1);
}

#else

bool SshWorker::available() { return true; }

QString SshWorker::libraryVersion()
{
    return QString::fromLatin1(ssh_version(0));
}

void SshWorker::globalInit()
{
    // Only one thread uses libssh at a time (this worker): no locking
    // callbacks are needed, and with the mbedTLS back end libssh refuses
    // to start unless told so.
    ssh_threads_set_callbacks(ssh_threads_get_noop());
    ssh_init();
}

void SshWorker::globalCleanup()
{
    ssh_finalize();
}

QString SshWorker::generateKey(const QString &privatePath, QString *error)
{
    ssh_key key = nullptr;
    if (ssh_pki_generate(SSH_KEYTYPE_ED25519, 0, &key) != SSH_OK) {
        if (error) *error = tr("Could not generate the key");
        return QString();
    }
    QDir().mkpath(QFileInfo(privatePath).absolutePath());
    QFile::remove(privatePath);
    if (ssh_pki_export_privkey_file(key, nullptr, nullptr, nullptr, privatePath.toLocal8Bit().constData()) != SSH_OK) {
        ssh_key_free(key);
        if (error) *error = tr("Could not write %1").arg(privatePath);
        return QString();
    }
    QFile::setPermissions(privatePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    char *b64 = nullptr;
    QString line;
    if (ssh_pki_export_pubkey_base64(key, &b64) == SSH_OK) {
        line = QStringLiteral("%1 %2 radiossh").arg(QString::fromLatin1(ssh_key_type_to_char(ssh_key_type(key))),
                                                   QString::fromLatin1(b64));
        ssh_string_free_char(b64);
        QFile pub(privatePath + QStringLiteral(".pub"));
        if (pub.open(QIODevice::WriteOnly | QIODevice::Text)) pub.write(line.toUtf8() + '\n');
    }
    ssh_key_free(key);
    return line;
}

QString SshWorker::publicKeyOf(const QString &privatePath, QString *error)
{
    ssh_key priv = nullptr;
    if (ssh_pki_import_privkey_file(privatePath.toLocal8Bit().constData(), nullptr, nullptr, nullptr, &priv) != SSH_OK) {
        if (error) *error = tr("Cannot read %1 (or it has a passphrase)").arg(privatePath);
        return QString();
    }
    ssh_key pub = nullptr;
    QString line;
    if (ssh_pki_export_privkey_to_pubkey(priv, &pub) == SSH_OK) {
        char *b64 = nullptr;
        if (ssh_pki_export_pubkey_base64(pub, &b64) == SSH_OK) {
            line = QStringLiteral("%1 %2").arg(QString::fromLatin1(ssh_key_type_to_char(ssh_key_type(pub))),
                                              QString::fromLatin1(b64));
            ssh_string_free_char(b64);
        }
        ssh_key_free(pub);
    }
    ssh_key_free(priv);
    return line;
}

namespace {

struct SessionGuard
{
    ssh_session s = nullptr;
    ssh_channel c = nullptr;
    ~SessionGuard()
    {
        if (c) {
            if (ssh_channel_is_open(c)) ssh_channel_close(c);
            ssh_channel_free(c);
        }
        if (s) {
            ssh_disconnect(s);
            ssh_free(s);
        }
    }
};

QString err(ssh_session s)
{
    return QString::fromLocal8Bit(ssh_get_error(s));
}

} // namespace

// The loopback bridge, connected here with a plain socket that libssh then
// owns: with the socket given (SSH_OPTIONS_FD), the host name is free to be
// the server's real name, which is what known_hosts entries are kept under.
static socket_t connectLoopback(quint16 port)
{
    socket_t fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == SSH_INVALID_SOCKET) return fd;
    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
#ifdef Q_OS_WIN
        ::closesocket(fd);
#else
        ::close(fd);
#endif
        return SSH_INVALID_SOCKET;
    }
    int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&one), sizeof(one));
    return fd;
}

void SshWorker::run()
{
    SessionGuard g;
    g.s = ssh_new();
    if (!g.s) {
        emit ended(tr("libssh could not create a session"), -1);
        return;
    }
    socket_t fd = connectLoopback(m_p.port);
    if (fd == SSH_INVALID_SOCKET) {
        emit ended(tr("SSH: cannot reach the radio bridge"), -1);
        return;
    }
    const QByteArray user = m_p.user.toUtf8();
    const QByteArray known = QDir::toNativeSeparators(m_p.knownHostsFile).toLocal8Bit();
    const QByteArray host = (m_p.hostIdentity.isEmpty() ? QStringLiteral("radiossh-server")
                                                        : m_p.hostIdentity).toLower().toUtf8();
    long timeout = 900;                 // seconds: a slow radio, a long key exchange
    bool processConfig = false;
    ssh_options_set(g.s, SSH_OPTIONS_FD, &fd);
    ssh_options_set(g.s, SSH_OPTIONS_HOST, host.constData());
    if (!user.isEmpty()) ssh_options_set(g.s, SSH_OPTIONS_USER, user.constData());
    ssh_options_set(g.s, SSH_OPTIONS_TIMEOUT, &timeout);
    ssh_options_set(g.s, SSH_OPTIONS_PROCESS_CONFIG, &processConfig);
    ssh_options_set(g.s, SSH_OPTIONS_KNOWNHOSTS, known.constData());
    ssh_options_set(g.s, SSH_OPTIONS_GLOBAL_KNOWNHOSTS, known.constData());
    // Compact algorithms first; each call may fail on a back end that lacks
    // one, which simply leaves libssh's defaults.
    ssh_options_set(g.s, SSH_OPTIONS_KEY_EXCHANGE,
                    "curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256,diffie-hellman-group14-sha256");
    ssh_options_set(g.s, SSH_OPTIONS_HOSTKEYS,
                    "ssh-ed25519,ecdsa-sha2-nistp256,rsa-sha2-512,rsa-sha2-256");
    ssh_options_set(g.s, SSH_OPTIONS_CIPHERS_C_S, "chacha20-poly1305@openssh.com,aes128-ctr,aes256-ctr,aes128-gcm@openssh.com");
    ssh_options_set(g.s, SSH_OPTIONS_CIPHERS_S_C, "chacha20-poly1305@openssh.com,aes128-ctr,aes256-ctr,aes128-gcm@openssh.com");
    ssh_options_set(g.s, SSH_OPTIONS_COMPRESSION, "yes");

    emit status(tr("SSH: key exchange..."));
    if (ssh_connect(g.s) != SSH_OK) {
        emit ended(tr("SSH connection failed: %1").arg(err(g.s)), -1);
        return;
    }
    if (m_stop) return;

    // ---- Host key -------------------------------------------------------------
    ssh_key srvKey = nullptr;
    if (ssh_get_server_publickey(g.s, &srvKey) != SSH_OK) {
        emit ended(tr("SSH: no host key from the server"), -1);
        return;
    }
    unsigned char *hash = nullptr;
    size_t hlen = 0;
    QString fingerprint;
    if (ssh_get_publickey_hash(srvKey, SSH_PUBLICKEY_HASH_SHA256, &hash, &hlen) == 0) {
        char *fp = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hlen);
        if (fp) {
            fingerprint = QString::fromLatin1(fp);
            ssh_string_free_char(fp);
        }
        ssh_clean_pubkey_hash(&hash);
    }
    const QString keyType = QString::fromLatin1(ssh_key_type_to_char(ssh_key_type(srvKey)));
    ssh_key_free(srvKey);

    const enum ssh_known_hosts_e state = ssh_session_is_known_server(g.s);
    if (state != SSH_KNOWN_HOSTS_OK) {
        if (state == SSH_KNOWN_HOSTS_ERROR) {
            emit ended(tr("SSH: cannot check the host key: %1").arg(err(g.s)), -1);
            return;
        }
        const bool changed = (state == SSH_KNOWN_HOSTS_CHANGED || state == SSH_KNOWN_HOSTS_OTHER);
        {
            QMutexLocker lock(&m_mutex);
            m_answer = -1;
        }
        emit hostKeyQuestion(fingerprint, keyType, changed);
        int answer;
        {
            QMutexLocker lock(&m_mutex);
            while (m_answer < 0) m_answered.wait(&m_mutex);
            answer = m_answer;
        }
        if (answer == Reject || m_stop) {
            emit ended(tr("SSH host key refused"), -1);
            return;
        }
        if (answer == AcceptSave) {
            QDir().mkpath(QFileInfo(m_p.knownHostsFile).absolutePath());
            if (ssh_session_update_known_hosts(g.s) != SSH_OK) {
                emit status(tr("Could not save the host key: %1").arg(err(g.s)));
            }
        }
    }

    // ---- Authentication ----------------------------------------------------------
    emit status(tr("SSH: authenticating as %1...").arg(m_p.user));
    int rc = SSH_AUTH_DENIED;
    if (!m_p.keyFile.isEmpty()) {
        ssh_key priv = nullptr;
        const QByteArray pass = m_p.keyPassphrase.toUtf8();
        if (ssh_pki_import_privkey_file(QDir::toNativeSeparators(m_p.keyFile).toLocal8Bit().constData(),
                                        pass.isEmpty() ? nullptr : pass.constData(), nullptr, nullptr, &priv) != SSH_OK) {
            emit ended(tr("SSH: cannot read the key %1 (wrong passphrase?)").arg(m_p.keyFile), -1);
            return;
        }
        rc = ssh_userauth_publickey(g.s, nullptr, priv);
        ssh_key_free(priv);
    }
    if (rc != SSH_AUTH_SUCCESS && !m_p.password.isEmpty()) {
        const QByteArray pw = m_p.password.toUtf8();
        rc = ssh_userauth_password(g.s, nullptr, pw.constData());
        if (rc == SSH_AUTH_DENIED && (ssh_userauth_list(g.s, nullptr) & SSH_AUTH_METHOD_INTERACTIVE)) {
            // Keyboard-interactive with a single password prompt, what PAM
            // usually offers.
            rc = ssh_userauth_kbdint(g.s, nullptr, nullptr);
            while (rc == SSH_AUTH_INFO && !m_stop) {
                const int n = ssh_userauth_kbdint_getnprompts(g.s);
                for (int i = 0; i < n; ++i) ssh_userauth_kbdint_setanswer(g.s, unsigned(i), pw.constData());
                rc = ssh_userauth_kbdint(g.s, nullptr, nullptr);
            }
        }
    }
    if (rc != SSH_AUTH_SUCCESS) {
        emit ended(tr("SSH authentication failed for %1").arg(m_p.user), -1);
        return;
    }
    if (m_stop) return;

    // ---- Shell ---------------------------------------------------------------------
    emit status(tr("SSH: opening the shell..."));
    g.c = ssh_channel_new(g.s);
    if (!g.c || ssh_channel_open_session(g.c) != SSH_OK) {
        emit ended(tr("SSH: cannot open a channel: %1").arg(err(g.s)), -1);
        return;
    }
    const QByteArray term = m_p.term.toLatin1();
    if (ssh_channel_request_pty_size(g.c, term.constData(), m_p.cols, m_p.rows) != SSH_OK
        || ssh_channel_request_shell(g.c) != SSH_OK) {
        emit ended(tr("SSH: the server refused the shell: %1").arg(err(g.s)), -1);
        return;
    }
    emit ready();

    char buf[4096];
    QString reason = tr("SSH session closed");
    while (!m_stop) {
        int n = ssh_channel_read_timeout(g.c, buf, sizeof(buf), 0, 40);
        if (n > 0) emit output(QByteArray(buf, n));
        else if (n == SSH_ERROR) {
            reason = tr("SSH error: %1").arg(err(g.s));
            break;
        }
        n = ssh_channel_read_timeout(g.c, buf, sizeof(buf), 1, 0);
        if (n > 0) emit output(QByteArray(buf, n));

        QByteArray out;
        int cols = 0, rows = 0;
        {
            QMutexLocker lock(&m_mutex);
            out.swap(m_pending);
            cols = m_newCols;
            rows = m_newRows;
            m_newCols = m_newRows = 0;
        }
        if (!out.isEmpty() && ssh_channel_write(g.c, out.constData(), uint32_t(out.size())) == SSH_ERROR) {
            reason = tr("SSH error: %1").arg(err(g.s));
            break;
        }
        if (cols > 0 && rows > 0) ssh_channel_change_pty_size(g.c, cols, rows);
        if (ssh_channel_is_eof(g.c) || !ssh_channel_is_open(g.c)) break;
    }
    int exitStatus = -1;
    if (g.c && !m_stop) {
        // Deprecated in libssh 0.11 in favour of ssh_channel_get_exit_state,
        // which 0.10 (Ubuntu 24.04) does not have.
QT_WARNING_PUSH
QT_WARNING_DISABLE_DEPRECATED
        exitStatus = ssh_channel_get_exit_status(g.c);
QT_WARNING_POP
    }
    emit ended(m_stop ? tr("Disconnected") : reason, exitStatus);
}

#endif
