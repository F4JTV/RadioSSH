/*
 * ShellProcess_unix.cpp - a shell behind a pseudo terminal, forkpty().
 *
 * The program has threads (the modem's audio and transmit threads), and
 * after fork() only async-signal-safe calls are allowed in the child: a
 * malloc lock held by another thread at the moment of the fork would
 * deadlock it.  Everything the child needs - user ids, groups, argument
 * and environment arrays - is therefore prepared before the fork, and the
 * child only calls setgroups, setgid, setuid, chdir, close and execve.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ShellProcess.h"

#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QSocketNotifier>
#include <QTimer>
#include <vector>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#if defined(__APPLE__) || defined(__FreeBSD__)
#include <util.h>
#else
#include <pty.h>
#endif

namespace {

struct UserInfo
{
    bool found = false;
    uid_t uid = 0;
    gid_t gid = 0;
    QByteArray name;
    QByteArray home;
    QByteArray shell;
};

UserInfo lookupUser(const QByteArray &name, uid_t uid, bool byName)
{
    UserInfo info;
    long bufSize = sysconf(_SC_GETPW_R_SIZE_MAX);
    if (bufSize <= 0) bufSize = 16384;
    std::vector<char> buf(static_cast<size_t>(bufSize));
    struct passwd pw;
    struct passwd *result = nullptr;
    const int rc = byName ? getpwnam_r(name.constData(), &pw, buf.data(), buf.size(), &result)
                          : getpwuid_r(uid, &pw, buf.data(), buf.size(), &result);
    if (rc != 0 || result == nullptr) return info;
    info.found = true;
    info.uid = pw.pw_uid;
    info.gid = pw.pw_gid;
    info.name = pw.pw_name;
    info.home = pw.pw_dir;
    info.shell = pw.pw_shell;
    return info;
}

class PtyProcess : public ShellProcess
{
public:
    explicit PtyProcess(QObject *parent) : ShellProcess(parent)
    {
        m_reap.setInterval(100);
        connect(&m_reap, &QTimer::timeout, this, [this] { reap(false); });
        m_kill.setSingleShot(true);
        connect(&m_kill, &QTimer::timeout, this, [this] {
            if (m_pid > 0) ::kill(-m_pid, SIGKILL);
        });
    }

    ~PtyProcess() override
    {
        if (m_pid > 0) {
            ::kill(-m_pid, SIGHUP);
            ::kill(-m_pid, SIGKILL);
            int status = 0;
            ::waitpid(m_pid, &status, 0);
        }
        closeMaster();
    }

    bool start(const Options &o, QString *error) override
    {
        // ---- Who the shell runs as --------------------------------------------
        const bool root = (::geteuid() == 0);
        UserInfo user;
        if (root && !o.systemUser.trimmed().isEmpty()) {
            user = lookupUser(o.systemUser.trimmed().toLocal8Bit(), 0, true);
            if (!user.found) {
                if (error) *error = QStringLiteral("No system user named %1").arg(o.systemUser);
                return false;
            }
        } else {
            user = lookupUser(QByteArray(), ::geteuid(), false);
        }
        const bool switchUser = root && user.found && user.uid != 0;

        std::vector<gid_t> groups;
        if (switchUser) {
            int n = 64;
            groups.resize(size_t(n));
            if (::getgrouplist(user.name.constData(), user.gid, groups.data(), &n) < 0) {
                groups.resize(size_t(n));
                ::getgrouplist(user.name.constData(), user.gid, groups.data(), &n);
            }
            groups.resize(size_t(qMax(n, 0)));
        }

        // ---- Program and arguments ----------------------------------------------
        QByteArray program = o.program.trimmed().toLocal8Bit();
        if (program.isEmpty()) program = user.shell;
        if (program.isEmpty()) program = qgetenv("SHELL");
        if (program.isEmpty()) program = "/bin/sh";

        std::vector<QByteArray> argStore;
        if (o.arguments.isEmpty() && o.program.trimmed().isEmpty()) {
            // A login shell: argv[0] starts with a dash.
            argStore.push_back("-" + QFileInfo(QString::fromLocal8Bit(program)).fileName().toLocal8Bit());
        } else {
            argStore.push_back(program);
            for (const QString &a : o.arguments) argStore.push_back(a.toLocal8Bit());
        }

        // ---- Environment -----------------------------------------------------------
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        // What belongs to the server process, not to the shell.
        for (const char *k : {"QT_QPA_PLATFORM", "QML_IMPORT_PATH", "QT_PLUGIN_PATH", "DISPLAY",
                              "WAYLAND_DISPLAY", "XDG_SESSION_ID", "DBUS_SESSION_BUS_ADDRESS",
                              "INVOCATION_ID", "JOURNAL_STREAM", "NOTIFY_SOCKET"}) {
            env.remove(QString::fromLatin1(k));
        }
        env.insert(QStringLiteral("TERM"), o.term.isEmpty() ? QStringLiteral("xterm-256color") : o.term);
        env.insert(QStringLiteral("COLUMNS"), QString::number(o.cols));
        env.insert(QStringLiteral("LINES"), QString::number(o.rows));
        if (!env.contains(QStringLiteral("LANG"))) env.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
        if (!env.contains(QStringLiteral("PATH")))
            env.insert(QStringLiteral("PATH"), QStringLiteral("/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"));
        if (user.found) {
            env.insert(QStringLiteral("HOME"), QString::fromLocal8Bit(user.home));
            env.insert(QStringLiteral("USER"), QString::fromLocal8Bit(user.name));
            env.insert(QStringLiteral("LOGNAME"), QString::fromLocal8Bit(user.name));
            env.insert(QStringLiteral("SHELL"), QString::fromLocal8Bit(program));
        }
        env.insert(QStringLiteral("RADIOSSH"), QStringLiteral("1"));
        for (auto it = o.environment.cbegin(); it != o.environment.cend(); ++it) env.insert(it.key(), it.value());
        std::vector<QByteArray> envStore;
        for (const QString &k : env.keys()) envStore.push_back((k + QLatin1Char('=') + env.value(k)).toLocal8Bit());

        std::vector<char *> argv;
        for (auto &a : argStore) argv.push_back(a.data());
        argv.push_back(nullptr);
        std::vector<char *> envp;
        for (auto &e : envStore) envp.push_back(e.data());
        envp.push_back(nullptr);

        QByteArray dir = o.workingDirectory.trimmed().toLocal8Bit();
        if (dir.isEmpty()) dir = user.home;
        if (dir.isEmpty() || !QFileInfo(QString::fromLocal8Bit(dir)).isDir()) dir = "/";

        // Resolve the program in PATH now: execvp is not async-signal-safe.
        QByteArray exe = program;
        if (!exe.contains('/')) {
            const QStringList path = env.value(QStringLiteral("PATH")).split(QLatin1Char(':'));
            for (const QString &p : path) {
                const QString candidate = QDir(p).filePath(QString::fromLocal8Bit(program));
                if (QFileInfo(candidate).isExecutable()) {
                    exe = candidate.toLocal8Bit();
                    break;
                }
            }
        }
        if (!QFileInfo(QString::fromLocal8Bit(exe)).isExecutable()) {
            if (error) *error = QStringLiteral("Shell %1 not found").arg(QString::fromLocal8Bit(program));
            return false;
        }
        const char *exePath = exe.constData();
        const char *dirPath = dir.constData();
        const uid_t uid = user.uid;
        const gid_t gid = user.gid;
        const long maxFd = qBound(256L, sysconf(_SC_OPEN_MAX), 65536L);

        struct winsize ws;
        std::memset(&ws, 0, sizeof(ws));
        ws.ws_col = static_cast<unsigned short>(qBound(10, o.cols, 1000));
        ws.ws_row = static_cast<unsigned short>(qBound(2, o.rows, 1000));

        struct termios tio;
        std::memset(&tio, 0, sizeof(tio));
        // A sane terminal: what a login on a console starts with.
        tio.c_iflag = ICRNL | IXON;
#ifdef IUTF8
        tio.c_iflag |= IUTF8;
#endif
        tio.c_oflag = OPOST | ONLCR;
        tio.c_cflag = CS8 | CREAD;
        tio.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN | ECHOCTL | ECHOKE;
        tio.c_cc[VINTR] = 0x03;
        tio.c_cc[VQUIT] = 0x1c;
        tio.c_cc[VERASE] = 0x7f;
        tio.c_cc[VKILL] = 0x15;
        tio.c_cc[VEOF] = 0x04;
        tio.c_cc[VSTART] = 0x11;
        tio.c_cc[VSTOP] = 0x13;
        tio.c_cc[VSUSP] = 0x1a;
        tio.c_cc[VMIN] = 1;
        tio.c_cc[VTIME] = 0;
        cfsetispeed(&tio, B38400);
        cfsetospeed(&tio, B38400);

        int master = -1;
        const pid_t pid = ::forkpty(&master, nullptr, &tio, &ws);
        if (pid < 0) {
            if (error) *error = QStringLiteral("forkpty: %1").arg(QString::fromLocal8Bit(std::strerror(errno)));
            return false;
        }
        if (pid == 0) {
            // ---- Child: async-signal-safe calls only ----------------------------
            for (int sig = 1; sig < NSIG; ++sig) ::signal(sig, SIG_DFL);
            sigset_t none;
            sigemptyset(&none);
            ::sigprocmask(SIG_SETMASK, &none, nullptr);
            for (long fd = 3; fd < maxFd; ++fd) ::close(int(fd));
            if (switchUser) {
                if (::setgroups(groups.size(), groups.data()) != 0) ::_exit(126);
                if (::setgid(gid) != 0) ::_exit(126);
                if (::setuid(uid) != 0) ::_exit(126);
            }
            if (::chdir(dirPath) != 0) (void)::chdir("/");
            ::execve(exePath, argv.data(), envp.data());
            ::_exit(127);
        }

        // ---- Parent ----------------------------------------------------------------
        m_pid = pid;
        m_master = master;
        ::fcntl(master, F_SETFL, ::fcntl(master, F_GETFL) | O_NONBLOCK);
        ::fcntl(master, F_SETFD, FD_CLOEXEC);
        m_readNotifier = new QSocketNotifier(master, QSocketNotifier::Read, this);
        connect(m_readNotifier, &QSocketNotifier::activated, this, [this] { readMaster(); });
        m_writeNotifier = new QSocketNotifier(master, QSocketNotifier::Write, this);
        m_writeNotifier->setEnabled(false);
        connect(m_writeNotifier, &QSocketNotifier::activated, this, [this] { flushWrites(); });
        return true;
    }

    void write(const QByteArray &data) override
    {
        if (m_master < 0) return;
        m_pendingWrite.append(data);
        flushWrites();
    }

    void resize(int cols, int rows) override
    {
        if (m_master < 0) return;
        struct winsize ws;
        std::memset(&ws, 0, sizeof(ws));
        ws.ws_col = static_cast<unsigned short>(qBound(10, cols, 1000));
        ws.ws_row = static_cast<unsigned short>(qBound(2, rows, 1000));
        ::ioctl(m_master, TIOCSWINSZ, &ws);
    }

    void setReadingPaused(bool paused) override
    {
        m_paused = paused;
        if (m_readNotifier) m_readNotifier->setEnabled(!paused);
    }

    void terminate() override
    {
        if (m_pid <= 0) return;
        ::kill(-m_pid, SIGHUP);
        ::kill(m_pid, SIGHUP);
        m_kill.start(2000);
        if (!m_reap.isActive()) m_reap.start();
    }

    bool isRunning() const override { return m_pid > 0; }
    qint64 processId() const override { return m_pid; }

private:
    void readMaster()
    {
        char buf[4096];
        for (int round = 0; round < 16; ++round) {
            const ssize_t n = ::read(m_master, buf, sizeof(buf));
            if (n > 0) {
                emit output(QByteArray(buf, int(n)));
                if (m_paused) return;
                continue;
            }
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
            // EIO or end of file: the last process holding the terminal is gone.
            if (m_readNotifier) m_readNotifier->setEnabled(false);
            if (!m_reap.isActive()) m_reap.start();
            reap(false);
            return;
        }
    }

    void flushWrites()
    {
        while (!m_pendingWrite.isEmpty() && m_master >= 0) {
            const ssize_t n = ::write(m_master, m_pendingWrite.constData(), size_t(m_pendingWrite.size()));
            if (n > 0) {
                m_pendingWrite.remove(0, int(n));
                continue;
            }
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
            m_pendingWrite.clear();
            break;
        }
        if (m_writeNotifier) m_writeNotifier->setEnabled(!m_pendingWrite.isEmpty());
    }

    void reap(bool block)
    {
        if (m_pid <= 0) return;
        int status = 0;
        const pid_t r = ::waitpid(m_pid, &status, block ? 0 : WNOHANG);
        if (r == 0) return;
        m_reap.stop();
        m_kill.stop();
        m_pid = -1;
        // Drain what the shell wrote last.
        if (m_master >= 0) {
            char buf[4096];
            ssize_t n;
            while ((n = ::read(m_master, buf, sizeof(buf))) > 0) emit output(QByteArray(buf, int(n)));
        }
        closeMaster();
        int code = -1;
        if (r > 0) {
            if (WIFEXITED(status)) code = WEXITSTATUS(status);
            else if (WIFSIGNALED(status)) code = 128 + WTERMSIG(status);
        }
        emit finished(code);
    }

    void closeMaster()
    {
        delete m_readNotifier;
        m_readNotifier = nullptr;
        delete m_writeNotifier;
        m_writeNotifier = nullptr;
        if (m_master >= 0) ::close(m_master);
        m_master = -1;
    }

    pid_t m_pid = -1;
    int m_master = -1;
    bool m_paused = false;
    QSocketNotifier *m_readNotifier = nullptr;
    QSocketNotifier *m_writeNotifier = nullptr;
    QByteArray m_pendingWrite;
    QTimer m_reap;
    QTimer m_kill;
};

} // namespace

ShellProcess *ShellProcess::create(QObject *parent)
{
    return new PtyProcess(parent);
}

QString ShellProcess::defaultShell()
{
    const UserInfo u = lookupUser(QByteArray(), ::geteuid(), false);
    if (u.found && !u.shell.isEmpty()) return QString::fromLocal8Bit(u.shell);
    const QByteArray s = qgetenv("SHELL");
    return s.isEmpty() ? QStringLiteral("/bin/sh") : QString::fromLocal8Bit(s);
}
