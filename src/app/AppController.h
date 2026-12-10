/*
 * AppController.h - what the QML interface sees of the program.
 *
 * Owns the modem (DirewolfEngine), the AX.25 links, the client session of
 * the moment with its terminal, the server (desktop), the station key and
 * the settings, and turns their state into properties and their actions
 * into invokable methods.  Methods that can fail return an empty string on
 * success and the reason otherwise, for the interface to show.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Crypto.h"
#include "Settings.h"

#include <QObject>
#include <functional>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class Ax25LinkManager;
class ClientSession;
class DirewolfEngine;
class LogModel;
class RadioServer;
class TerminalEmulator;

class AppController : public QObject
{
    Q_OBJECT
    // ---- General ------------------------------------------------------------------
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString platform READ platform CONSTANT)
    Q_PROPERTY(bool mobile READ mobile CONSTANT)
    Q_PROPERTY(QString direwolfVersion READ direwolfVersion CONSTANT)
    Q_PROPERTY(bool sshAvailable READ sshAvailable CONSTANT)
    Q_PROPERTY(QString sshVersion READ sshVersion CONSTANT)
    Q_PROPERTY(bool hasServer READ hasServer CONSTANT)
    Q_PROPERTY(bool runningAsRoot READ runningAsRoot CONSTANT)
    Q_PROPERTY(QString monoFamily READ monoFamily CONSTANT)
    Q_PROPERTY(bool flatRendering READ flatRendering CONSTANT)
    Q_PROPERTY(QString configFolder READ configFolder CONSTANT)
    Q_PROPERTY(QVariantMap config READ config NOTIFY configChanged)
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY configChanged)
    Q_PROPERTY(QString myCall READ myCall NOTIFY configChanged)
    Q_PROPERTY(QObject *log READ log CONSTANT)
    // ---- Modem ----------------------------------------------------------------------
    Q_PROPERTY(QString modemState READ modemState NOTIFY modemChanged)
    Q_PROPERTY(QString modemDescription READ modemDescription NOTIFY modemChanged)
    Q_PROPERTY(bool dcd READ dcd NOTIFY channelChanged)
    Q_PROPERTY(bool ptt READ ptt NOTIFY channelChanged)
    // ---- Session -------------------------------------------------------------------
    Q_PROPERTY(QObject *terminal READ terminal CONSTANT)
    Q_PROPERTY(QString sessionState READ sessionState NOTIFY sessionChanged)
    Q_PROPERTY(bool sessionActive READ sessionActive NOTIFY sessionChanged)
    Q_PROPERTY(bool sessionBusy READ sessionBusy NOTIFY sessionChanged)
    Q_PROPERTY(QString sessionTitle READ sessionTitle NOTIFY sessionChanged)
    Q_PROPERTY(bool sessionSsh READ sessionSsh NOTIFY sessionChanged)
    Q_PROPERTY(bool lineMode READ lineMode WRITE setLineMode NOTIFY sessionChanged)
    Q_PROPERTY(bool compressionActive READ compressionActive NOTIFY sessionChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(QString statsText READ statsText NOTIFY statsChanged)
    Q_PROPERTY(bool passwordPrompt READ passwordPrompt NOTIFY passwordPromptChanged)
    // ---- Server ---------------------------------------------------------------------
    Q_PROPERTY(bool serverRunning READ serverRunning NOTIFY serverChanged)
    Q_PROPERTY(QString serverCallsign READ serverCallsign NOTIFY serverChanged)
    Q_PROPERTY(QString serverFingerprint READ serverFingerprint NOTIFY serverChanged)
    Q_PROPERTY(QString serverTcp READ serverTcp NOTIFY serverChanged)
    Q_PROPERTY(QVariantList serverSessions READ serverSessions NOTIFY serverSessionsChanged)
    Q_PROPERTY(QVariantList accounts READ accounts NOTIFY accountsChanged)
    // ---- Keys -------------------------------------------------------------------------
    Q_PROPERTY(QString clientPublicKey READ clientPublicKey NOTIFY keysChanged)
    Q_PROPERTY(QString clientFingerprint READ clientFingerprint NOTIFY keysChanged)
    Q_PROPERTY(QVariantList knownServers READ knownServers NOTIFY keysChanged)
    Q_PROPERTY(QString sshKeyPath READ sshKeyPath CONSTANT)
    Q_PROPERTY(QString sshPublicKey READ sshPublicKey NOTIFY keysChanged)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    void setOverrides(bool noModem, const QString &modemConf);
    // After the window is up: key, modem, server.
    void startup();

    // General
    QString version() const;
    QString platform() const;
    bool mobile() const;
    QString direwolfVersion() const;
    bool sshAvailable() const;
    QString sshVersion() const;
    bool hasServer() const;
    bool runningAsRoot() const;
    QString monoFamily() const;
    bool flatRendering() const;
    QString configFolder() const;
    QVariantMap config() const { return m_settings.toMap(); }
    QVariantList profiles() const;
    QString myCall() const { return m_settings.radio.myCall(); }
    QObject *log() const;
    const Settings &settings() const { return m_settings; }

    // Modem
    QString modemState() const;
    QString modemDescription() const;
    bool dcd() const { return m_dcd; }
    bool ptt() const { return m_ptt; }

    // Session
    QObject *terminal() const;
    QString sessionState() const;
    bool sessionActive() const;
    bool sessionBusy() const;
    QString sessionTitle() const { return m_sessionTitle; }
    bool sessionSsh() const { return m_sessionSsh; }
    bool lineMode() const { return m_lineMode; }
    void setLineMode(bool on);
    bool compressionActive() const;
    QString statusText() const { return m_status; }
    QString statsText() const;
    bool passwordPrompt() const { return m_passwordPrompt; }

    // Server
    bool serverRunning() const;
    QString serverCallsign() const;
    QString serverFingerprint() const;
    QString serverTcp() const;
    QVariantList serverSessions() const;
    QVariantList accounts() const;

    // Keys
    QString clientPublicKey() const;
    QString clientFingerprint() const;
    QVariantList knownServers() const;
    QString sshKeyPath() const;
    QString sshPublicKey() const;

    // ---- Invokables ---------------------------------------------------------------------
    Q_INVOKABLE QString saveConfig(const QVariantMap &map);
    Q_INVOKABLE void startModem();
    Q_INVOKABLE void stopModem();

    Q_INVOKABLE QVariantMap newProfile() const;
    Q_INVOKABLE QString saveProfile(const QVariantMap &map);
    Q_INVOKABLE void deleteProfile(const QString &id);
    Q_INVOKABLE QVariantMap profile(const QString &id) const;
    // What to ask before connecting: "", "password", "ssh-password", "passphrase".
    Q_INVOKABLE QString profileSecret(const QString &id) const;
    Q_INVOKABLE QString connectProfile(const QString &id, const QString &secret);
    Q_INVOKABLE void disconnectSession();
    Q_INVOKABLE void abortSession();
    Q_INVOKABLE void terminalInput(const QByteArray &data);
    Q_INVOKABLE void sendLine(const QString &line, bool hidden);
    Q_INVOKABLE void sendControl(const QString &name);
    Q_INVOKABLE void answerHostKey(int answer);
    Q_INVOKABLE void clearTerminal();

    Q_INVOKABLE QString startServer();
    Q_INVOKABLE void stopServer();
    Q_INVOKABLE void kickSession(int index);
    Q_INVOKABLE QVariantMap account(const QString &name) const;
    Q_INVOKABLE QString saveAccount(const QVariantMap &map);
    Q_INVOKABLE QString deleteAccount(const QString &name);
    Q_INVOKABLE QString setAccountPassword(const QString &name, const QString &password);
    Q_INVOKABLE QString clearAccountPassword(const QString &name);
    Q_INVOKABLE QString addAccountKey(const QString &name, const QString &line);
    Q_INVOKABLE QString removeAccountKey(const QString &name, int index);

    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE QString clipboardText() const;
    Q_INVOKABLE QString regenerateClientKey();
    Q_INVOKABLE QString removeKnownServer(const QString &identity);
    Q_INVOKABLE QString generateSshKey();

    Q_INVOKABLE QVariantList audioInputs() const;
    Q_INVOKABLE QVariantList audioOutputs() const;
    Q_INVOKABLE QStringList serialPorts() const;
    Q_INVOKABLE QString urlToPath(const QString &url) const;

signals:
    void configChanged();
    void modemChanged();
    void channelChanged();
    void sessionChanged();
    void statusChanged();
    void statsChanged();
    void passwordPromptChanged();
    void serverChanged();
    void serverSessionsChanged();
    void accountsChanged();
    void keysChanged();
    void hostKeyQuestion(const QString &identity, const QString &fingerprint, const QString &keyType,
                         bool changed, bool ssh);
    void announce(const QString &title, const QString &text);
    void bell();
    void sessionEnded(const QString &reason);
    void attention();

private:
    void logLine(const QString &source, const QString &level, const QString &text);
    void applyServerConfig();
    void startModemNow();
    void onSessionEnded(const QString &reason);
    void checkPasswordPrompt();
    QString writeAccounts(const std::function<bool(QString *)> &change);
    void setStatus(const QString &s);

    Settings m_settings;
    DirewolfEngine *m_engine = nullptr;
    Ax25LinkManager *m_links = nullptr;
    RadioServer *m_server = nullptr;
    TerminalEmulator *m_term = nullptr;
    LogModel *m_log = nullptr;
    QPointer<ClientSession> m_session;
    crypto::KeyPair m_key;
    QString m_sessionTitle;
    bool m_sessionSsh = false;
    bool m_lineMode = true;
    QString m_status;
    bool m_dcd = false;
    bool m_ptt = false;
    bool m_passwordPrompt = false;
    bool m_noModem = false;
    QString m_modemConfOverride;
    bool m_restartModem = false;
    QTimer m_promptTimer;
};
