/*
 * ShellProcess_win.cpp - a shell behind a Windows pseudo console (ConPTY).
 *
 * The ConPTY functions are looked up at run time in kernel32: they exist
 * from Windows 10 1809, and a missing entry point gives a clear message
 * instead of a program that refuses to start.
 *
 * Output is read on a thread of its own (ReadFile on an anonymous pipe
 * blocks); the end of the shell is seen on its process handle with a
 * QWinEventNotifier, after which the pseudo console is closed, which flushes
 * and closes the output pipe and ends the reader.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ShellProcess.h"

#include <QDir>
#include <QPointer>
#include <QThread>
#include <QWinEventNotifier>
#include <atomic>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016
#endif

namespace {

using HPCON_T = void *;
using CreatePseudoConsoleFn = HRESULT(WINAPI *)(COORD, HANDLE, HANDLE, DWORD, HPCON_T *);
using ResizePseudoConsoleFn = HRESULT(WINAPI *)(HPCON_T, COORD);
using ClosePseudoConsoleFn = void(WINAPI *)(HPCON_T);

struct ConPtyApi
{
    CreatePseudoConsoleFn create = nullptr;
    ResizePseudoConsoleFn resize = nullptr;
    ClosePseudoConsoleFn close = nullptr;
    bool ok() const { return create && resize && close; }

    static const ConPtyApi &get()
    {
        static ConPtyApi api = [] {
            ConPtyApi a;
            HMODULE k32 = ::GetModuleHandleW(L"kernel32.dll");
            if (k32) {
                a.create = reinterpret_cast<CreatePseudoConsoleFn>(::GetProcAddress(k32, "CreatePseudoConsole"));
                a.resize = reinterpret_cast<ResizePseudoConsoleFn>(::GetProcAddress(k32, "ResizePseudoConsole"));
                a.close = reinterpret_cast<ClosePseudoConsoleFn>(::GetProcAddress(k32, "ClosePseudoConsole"));
            }
            return a;
        }();
        return api;
    }
};

COORD coord(int cols, int rows)
{
    COORD c;
    c.X = SHORT(qBound(10, cols, 1000));
    c.Y = SHORT(qBound(2, rows, 1000));
    return c;
}

class ReaderThread : public QThread
{
public:
    ReaderThread(HANDLE pipe, ShellProcess *owner) : m_pipe(pipe), m_owner(owner) {}
    std::atomic<bool> paused{false};

protected:
    void run() override
    {
        char buf[4096];
        for (;;) {
            while (paused.load() && !isInterruptionRequested()) QThread::msleep(50);
            DWORD n = 0;
            if (!::ReadFile(m_pipe, buf, sizeof(buf), &n, nullptr) || n == 0) break;
            const QByteArray data(buf, int(n));
            QPointer<ShellProcess> owner = m_owner;
            QMetaObject::invokeMethod(m_owner, [owner, data] {
                if (owner) emit owner->output(data);
            }, Qt::QueuedConnection);
        }
    }

private:
    HANDLE m_pipe;
    ShellProcess *m_owner;
};

class ConPtyProcess : public ShellProcess
{
public:
    explicit ConPtyProcess(QObject *parent) : ShellProcess(parent) {}

    ~ConPtyProcess() override
    {
        if (m_process) ::TerminateProcess(m_process, 1);
        shutdown();
    }

    bool start(const Options &o, QString *error) override
    {
        const ConPtyApi &api = ConPtyApi::get();
        if (!api.ok()) {
            if (error) *error = QStringLiteral("This Windows has no pseudo console (ConPTY needs Windows 10 1809 or later)");
            return false;
        }

        HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
        if (!::CreatePipe(&inRead, &inWrite, nullptr, 0) || !::CreatePipe(&outRead, &outWrite, nullptr, 0)) {
            if (error) *error = QStringLiteral("CreatePipe failed (%1)").arg(::GetLastError());
            return false;
        }
        HPCON_T hpc = nullptr;
        const HRESULT hr = api.create(coord(o.cols, o.rows), inRead, outWrite, 0, &hpc);
        // The console holds its own references to its ends of the pipes.
        ::CloseHandle(inRead);
        ::CloseHandle(outWrite);
        if (FAILED(hr)) {
            ::CloseHandle(inWrite);
            ::CloseHandle(outRead);
            if (error) *error = QStringLiteral("CreatePseudoConsole failed (0x%1)").arg(quint32(hr), 8, 16, QLatin1Char('0'));
            return false;
        }

        SIZE_T attrSize = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
        std::vector<char> attrBuf(attrSize);
        auto *attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
        if (!::InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize)
            || !::UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hpc, sizeof(hpc), nullptr, nullptr)) {
            api.close(hpc);
            ::CloseHandle(inWrite);
            ::CloseHandle(outRead);
            if (error) *error = QStringLiteral("Could not attach the pseudo console (%1)").arg(::GetLastError());
            return false;
        }

        STARTUPINFOEXW si;
        ZeroMemory(&si, sizeof(si));
        si.StartupInfo.cb = sizeof(si);
        si.lpAttributeList = attrs;

        QString program = o.program.trimmed();
        if (program.isEmpty()) program = defaultShell();
        QString commandLine = program.contains(QLatin1Char(' ')) && !program.startsWith(QLatin1Char('"'))
                                  ? QLatin1Char('"') + program + QLatin1Char('"') : program;
        for (const QString &a : o.arguments) {
            commandLine += QLatin1Char(' ');
            commandLine += a.contains(QLatin1Char(' ')) ? QLatin1Char('"') + a + QLatin1Char('"') : a;
        }
        std::wstring cmd = commandLine.toStdWString();
        QString dir = o.workingDirectory.trimmed();
        if (dir.isEmpty() || !QDir(dir).exists()) dir = QDir::homePath();
        const std::wstring wdir = QDir::toNativeSeparators(dir).toStdWString();

        // The environment: the server's own, plus what the session adds.
        std::wstring envBlock;
        {
            LPWCH current = ::GetEnvironmentStringsW();
            QMap<QString, QString> env;
            for (LPWCH p = current; p && *p; p += wcslen(p) + 1) {
                const QString entry = QString::fromWCharArray(p);
                const int eq = entry.indexOf(QLatin1Char('='), 1);
                if (eq > 0) env.insert(entry.left(eq), entry.mid(eq + 1));
            }
            if (current) ::FreeEnvironmentStringsW(current);
            env.remove(QStringLiteral("QT_QPA_PLATFORM"));
            env.insert(QStringLiteral("RADIOSSH"), QStringLiteral("1"));
            for (auto it = o.environment.cbegin(); it != o.environment.cend(); ++it) env.insert(it.key(), it.value());
            for (auto it = env.cbegin(); it != env.cend(); ++it) {
                envBlock += (it.key() + QLatin1Char('=') + it.value()).toStdWString();
                envBlock.push_back(L'\0');
            }
            envBlock.push_back(L'\0');
        }

        PROCESS_INFORMATION pi;
        ZeroMemory(&pi, sizeof(pi));
        const BOOL ok = ::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                                         EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                                         envBlock.data(), wdir.c_str(), &si.StartupInfo, &pi);
        ::DeleteProcThreadAttributeList(attrs);
        if (!ok) {
            const DWORD err = ::GetLastError();
            api.close(hpc);
            ::CloseHandle(inWrite);
            ::CloseHandle(outRead);
            if (error) *error = QStringLiteral("Could not start %1 (error %2)").arg(program).arg(err);
            return false;
        }
        ::CloseHandle(pi.hThread);

        m_hpc = hpc;
        m_input = inWrite;
        m_output = outRead;
        m_process = pi.hProcess;
        m_pid = pi.dwProcessId;

        m_reader = new ReaderThread(m_output, this);
        m_reader->start();

        m_exitNotifier = new QWinEventNotifier(m_process, this);
        connect(m_exitNotifier, &QWinEventNotifier::activated, this, [this] { onExited(); });
        return true;
    }

    void write(const QByteArray &data) override
    {
        if (!m_input) return;
        const char *p = data.constData();
        qint64 left = data.size();
        while (left > 0) {
            DWORD n = 0;
            if (!::WriteFile(m_input, p, DWORD(left), &n, nullptr)) break;
            p += n;
            left -= n;
        }
    }

    void resize(int cols, int rows) override
    {
        if (m_hpc) ConPtyApi::get().resize(m_hpc, coord(cols, rows));
    }

    void setReadingPaused(bool paused) override
    {
        if (m_reader) static_cast<ReaderThread *>(m_reader)->paused.store(paused);
    }

    void terminate() override
    {
        if (m_process) ::TerminateProcess(m_process, 1);
    }

    bool isRunning() const override { return m_process != nullptr; }
    qint64 processId() const override { return qint64(m_pid); }

private:
    void onExited()
    {
        DWORD code = 0;
        ::GetExitCodeProcess(m_process, &code);
        if (m_exitNotifier) m_exitNotifier->setEnabled(false);
        shutdown();
        emit finished(int(code));
    }

    void shutdown()
    {
        if (m_reader) static_cast<ReaderThread *>(m_reader)->paused.store(false);
        // Closing the console flushes its last output and breaks the pipe,
        // which ends the reader.
        if (m_hpc) {
            ConPtyApi::get().close(m_hpc);
            m_hpc = nullptr;
        }
        if (m_input) {
            ::CloseHandle(m_input);
            m_input = nullptr;
        }
        if (m_reader) {
            m_reader->requestInterruption();
            if (!m_reader->wait(3000)) {
                // Should not happen once the console is closed; never hang
                // the server on it.
                m_reader->terminate();
                m_reader->wait(1000);
            }
            delete m_reader;
            m_reader = nullptr;
        }
        if (m_output) {
            ::CloseHandle(m_output);
            m_output = nullptr;
        }
        if (m_process) {
            ::CloseHandle(m_process);
            m_process = nullptr;
        }
    }

    HPCON_T m_hpc = nullptr;
    HANDLE m_input = nullptr;
    HANDLE m_output = nullptr;
    HANDLE m_process = nullptr;
    DWORD m_pid = 0;
    QThread *m_reader = nullptr;
    QWinEventNotifier *m_exitNotifier = nullptr;
};

} // namespace

ShellProcess *ShellProcess::create(QObject *parent)
{
    return new ConPtyProcess(parent);
}

QString ShellProcess::defaultShell()
{
    const QString comspec = qEnvironmentVariable("COMSPEC");
    return comspec.isEmpty() ? QStringLiteral("cmd.exe") : comspec;
}
