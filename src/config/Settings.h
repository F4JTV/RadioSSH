/*
 * Settings.h - everything the operator sets, in config.json.
 *
 * Shared by the application and the headless server.  The radio part
 * (station, modem, channel access) is RadioConfig, taken from AX25Chess;
 * the AX.25 link parameters, the connection profiles, the terminal, the
 * server and the interface are here.  QML sees the whole as a nested map
 * and saves it back the same way.
 *
 * No password is ever written here: the clear-mode protocol needs none
 * stored, and SSH passwords are asked for at each connection.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "RadioConfig.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// AX.25 connected mode, written into the generated direwolf.conf.
struct LinkConfig
{
    int paclen = 128;        // bytes per I frame
    int maxframe = 4;        // window, modulo 8
    int emaxframe = 16;      // window, modulo 128 (v2.2)
    int frack = 4;           // seconds before a retry (the link layer adapts it)
    int retry = 10;          // retries before giving up
    bool v22 = true;         // try AX.25 v2.2 (SABME) first

    QString confText() const;
    QJsonObject toJson() const;
    static LinkConfig fromJson(const QJsonObject &json);
};

struct TerminalConfig
{
    int fontSize = 13;
    int scrollback = 3000;
    int keyBatchMs = 300;    // full mode: keystrokes gathered this long
    bool bell = true;

    QJsonObject toJson() const;
    static TerminalConfig fromJson(const QJsonObject &json);
};

// One saved destination.
struct Profile
{
    QString id;                       // stable key, generated
    QString name;
    QString transport = QStringLiteral("radio");   // radio | tcp
    QString server;                   // radio: the server's callsign
    QString path;                     // radio: digipeaters
    QString host;                     // tcp
    int port = 7322;                  // tcp
    QString mode = QStringLiteral("shell");        // shell (clear) | ssh
    QString user;                     // clear mode account name
    QString auth = QStringLiteral("key");          // key | password
    bool compression = true;
    bool lineMode = true;
    QString sshUser;
    QString sshAuth = QStringLiteral("password");  // password | key
    QString sshKeyFile;

    QJsonObject toJson() const;
    static Profile fromJson(const QJsonObject &json);
};

struct ServerConfig
{
    bool enabled = false;
    QString callsign;                 // empty: the station callsign with SSID 10
    bool allowShell = true;
    QString shell;                    // empty: the system default
    bool allowSsh = false;            // relay SSH mode to an sshd
    QString sshHost = QStringLiteral("127.0.0.1");
    int sshPort = 22;
    QStringList sshCallsigns;         // who may use the relay; empty: nobody
    bool tcpEnabled = false;
    QString tcpAddress = QStringLiteral("0.0.0.0");
    int tcpPort = 7322;
    int maxSessions = 2;
    int idleMinutes = 30;
    int outputDelayMs = 300;          // shell output gathered this long
    bool allowCompression = true;
    QString banner = QStringLiteral("Welcome to %CALL% - RadioSSH. Session is in clear text.");

    QString effectiveCallsign(const QString &stationCall) const;
    QJsonObject toJson() const;
    static ServerConfig fromJson(const QJsonObject &json);
};

struct UiConfig
{
    QString theme = QStringLiteral("dark");     // dark, light, red, amber
    bool keepScreenOn = true;                  // Android, while in front
    bool keepRunning = true;                   // Android, foreground service while connected
    int windowWidth = 0;                       // desktop, last size
    int windowHeight = 0;
    QString lastProfile;

    QJsonObject toJson() const;
    static UiConfig fromJson(const QJsonObject &json);
};

struct Settings
{
    RadioConfig radio;
    LinkConfig link;
    TerminalConfig terminal;
    QList<Profile> profiles;
    ServerConfig server;
    UiConfig ui;
    bool configured = false;          // false until the first save

    QJsonObject toJson() const;
    static Settings fromJson(const QJsonObject &json);
    QVariantMap toMap() const { return toJson().toVariantMap(); }
    static Settings fromMap(const QVariantMap &map) { return fromJson(QJsonObject::fromVariantMap(map)); }

    const Profile *profile(const QString &id) const;

    static QString configPath();
    static Settings load(const QString &path = QString());
    bool save(const QString &path = QString(), QString *error = nullptr) const;

    // Files beside config.json.
    static QString clientKeyPath();     // our RadioSSH key
    static QString hostKeyPath();       // the server's host key
    static QString knownServersPath();  // host keys of servers seen (clear mode)
    static QString sshKnownHostsPath(); // SSH mode, OpenSSH format
};
