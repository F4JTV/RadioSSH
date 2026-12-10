/*
 * ShellProcess.h - a shell behind a pseudo terminal.
 *
 * Linux (and other Unix systems): forkpty(), the shell is the session
 * leader of a new terminal, resized with TIOCSWINSZ.  When the server runs
 * as root, the shell runs as the system user the account maps to.
 *
 * Windows: ConPTY (CreatePseudoConsole, Windows 10 1809 and later), the
 * shell is cmd.exe or PowerShell; the console renders its screen as VT
 * sequences, which the client's terminal emulator understands.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>

class ShellProcess : public QObject
{
    Q_OBJECT

public:
    struct Options
    {
        QString program;          // empty: the user's login shell / cmd.exe
        QStringList arguments;    // empty: a login shell (-l semantics)
        QString workingDirectory; // empty: the user's home
        QString systemUser;       // Unix, server running as root: run as this user
        QString term = QStringLiteral("xterm-256color");
        int cols = 80;
        int rows = 24;
        QMap<QString, QString> environment;   // added to the inherited one
    };

    static ShellProcess *create(QObject *parent = nullptr);
    // The shell used when Options::program is empty, for display.
    static QString defaultShell();

    explicit ShellProcess(QObject *parent = nullptr) : QObject(parent) {}
    ~ShellProcess() override = default;

    virtual bool start(const Options &options, QString *error) = 0;
    virtual void write(const QByteArray &data) = 0;
    virtual void resize(int cols, int rows) = 0;
    // Stop reading the shell's output (its writes then block): the radio
    // has more queued than it can carry.
    virtual void setReadingPaused(bool paused) = 0;
    // Hang up: SIGHUP then SIGKILL / TerminateProcess.  finished() follows.
    virtual void terminate() = 0;
    virtual bool isRunning() const = 0;
    virtual qint64 processId() const = 0;

signals:
    void output(const QByteArray &data);
    void finished(int exitCode);
};
