/*
 * Settings.cpp - everything the operator sets, in config.json.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Settings.h"
#include "Callsign.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>

namespace {
QString str(const QJsonObject &o, const char *k, const QString &def = QString())
{
    return o.value(QLatin1String(k)).toString(def);
}
int num(const QJsonObject &o, const char *k, int def, int lo, int hi)
{
    return qBound(lo, o.value(QLatin1String(k)).toInt(def), hi);
}
bool flag(const QJsonObject &o, const char *k, bool def)
{
    return o.value(QLatin1String(k)).toBool(def);
}
QString oneOf(const QString &v, const QStringList &allowed)
{
    return allowed.contains(v) ? v : allowed.first();
}
} // namespace


// ---- LinkConfig -----------------------------------------------------------------

QString LinkConfig::confText() const
{
    return QStringLiteral(
        "\n# AX.25 connected mode (Settings -> Link).\n"
        "PACLEN    %1\n"
        "MAXFRAME  %2\n"
        "EMAXFRAME %3\n"
        "FRACK     %4\n"
        "RETRY     %5\n"
        "MAXV22    %6\n")
        .arg(paclen).arg(maxframe).arg(emaxframe).arg(frack).arg(retry)
        .arg(v22 ? qMax(1, retry / 3) : 0);
}

QJsonObject LinkConfig::toJson() const
{
    return {{QStringLiteral("paclen"), paclen}, {QStringLiteral("maxframe"), maxframe},
            {QStringLiteral("emaxframe"), emaxframe}, {QStringLiteral("frack"), frack},
            {QStringLiteral("retry"), retry}, {QStringLiteral("v22"), v22}};
}

LinkConfig LinkConfig::fromJson(const QJsonObject &j)
{
    LinkConfig c;
    c.paclen = num(j, "paclen", c.paclen, 32, 1024);
    c.maxframe = num(j, "maxframe", c.maxframe, 1, 7);
    c.emaxframe = num(j, "emaxframe", c.emaxframe, 1, 63);
    c.frack = num(j, "frack", c.frack, 1, 15);
    c.retry = num(j, "retry", c.retry, 1, 15);
    c.v22 = flag(j, "v22", c.v22);
    return c;
}


// ---- TerminalConfig -----------------------------------------------------------------

QJsonObject TerminalConfig::toJson() const
{
    return {{QStringLiteral("font_size"), fontSize}, {QStringLiteral("scrollback"), scrollback},
            {QStringLiteral("key_batch_ms"), keyBatchMs}, {QStringLiteral("bell"), bell}};
}

TerminalConfig TerminalConfig::fromJson(const QJsonObject &j)
{
    TerminalConfig c;
    c.fontSize = num(j, "font_size", c.fontSize, 7, 40);
    c.scrollback = num(j, "scrollback", c.scrollback, 100, 50000);
    c.keyBatchMs = num(j, "key_batch_ms", c.keyBatchMs, 0, 3000);
    c.bell = flag(j, "bell", c.bell);
    return c;
}


// ---- Profile ----------------------------------------------------------------------------

QJsonObject Profile::toJson() const
{
    return {{QStringLiteral("id"), id}, {QStringLiteral("name"), name},
            {QStringLiteral("transport"), transport}, {QStringLiteral("server"), server},
            {QStringLiteral("path"), path}, {QStringLiteral("host"), host},
            {QStringLiteral("port"), port}, {QStringLiteral("mode"), mode},
            {QStringLiteral("user"), user}, {QStringLiteral("auth"), auth},
            {QStringLiteral("compression"), compression}, {QStringLiteral("line_mode"), lineMode},
            {QStringLiteral("ssh_user"), sshUser}, {QStringLiteral("ssh_auth"), sshAuth},
            {QStringLiteral("ssh_key_file"), sshKeyFile}};
}

Profile Profile::fromJson(const QJsonObject &j)
{
    Profile p;
    p.id = str(j, "id");
    if (p.id.isEmpty()) p.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    p.name = str(j, "name").trimmed();
    p.transport = oneOf(str(j, "transport"), {QStringLiteral("radio"), QStringLiteral("tcp")});
    p.server = callsign::normalize(str(j, "server"));
    p.path = callsign::normalizePath(str(j, "path"));
    p.host = str(j, "host").trimmed();
    p.port = num(j, "port", p.port, 1, 65535);
    p.mode = oneOf(str(j, "mode"), {QStringLiteral("shell"), QStringLiteral("ssh")});
    p.user = str(j, "user").trimmed();
    p.auth = oneOf(str(j, "auth"), {QStringLiteral("key"), QStringLiteral("password")});
    p.compression = flag(j, "compression", p.compression);
    p.lineMode = flag(j, "line_mode", p.lineMode);
    p.sshUser = str(j, "ssh_user").trimmed();
    p.sshAuth = oneOf(str(j, "ssh_auth"), {QStringLiteral("password"), QStringLiteral("key")});
    p.sshKeyFile = str(j, "ssh_key_file").trimmed();
    if (p.name.isEmpty()) p.name = p.transport == QLatin1String("tcp") ? p.host : p.server;
    return p;
}


// ---- ServerConfig --------------------------------------------------------------------------

QString ServerConfig::effectiveCallsign(const QString &stationCall) const
{
    const QString c = callsign::normalize(callsign);
    if (callsign::isValid(c)) return c;
    const QString base = callsign::base(stationCall);
    return base.isEmpty() ? QString() : base + QStringLiteral("-10");
}

QJsonObject ServerConfig::toJson() const
{
    return {{QStringLiteral("enabled"), enabled}, {QStringLiteral("callsign"), callsign},
            {QStringLiteral("allow_shell"), allowShell}, {QStringLiteral("shell"), shell},
            {QStringLiteral("allow_ssh"), allowSsh}, {QStringLiteral("ssh_host"), sshHost},
            {QStringLiteral("ssh_port"), sshPort},
            {QStringLiteral("ssh_callsigns"), QJsonArray::fromStringList(sshCallsigns)},
            {QStringLiteral("tcp_enabled"), tcpEnabled}, {QStringLiteral("tcp_address"), tcpAddress},
            {QStringLiteral("tcp_port"), tcpPort}, {QStringLiteral("max_sessions"), maxSessions},
            {QStringLiteral("idle_minutes"), idleMinutes}, {QStringLiteral("output_delay_ms"), outputDelayMs},
            {QStringLiteral("allow_compression"), allowCompression}, {QStringLiteral("banner"), banner}};
}

ServerConfig ServerConfig::fromJson(const QJsonObject &j)
{
    ServerConfig c;
    c.enabled = flag(j, "enabled", c.enabled);
    c.callsign = callsign::normalize(str(j, "callsign"));
    c.allowShell = flag(j, "allow_shell", c.allowShell);
    c.shell = str(j, "shell").trimmed();
    c.allowSsh = flag(j, "allow_ssh", c.allowSsh);
    c.sshHost = str(j, "ssh_host", c.sshHost).trimmed();
    if (c.sshHost.isEmpty()) c.sshHost = QStringLiteral("127.0.0.1");
    c.sshPort = num(j, "ssh_port", c.sshPort, 1, 65535);
    c.sshCallsigns.clear();
    for (const auto &v : j.value(QStringLiteral("ssh_callsigns")).toArray()) {
        const QString s = v.toString().trimmed().toUpper();
        if (!s.isEmpty()) c.sshCallsigns << s;
    }
    c.tcpEnabled = flag(j, "tcp_enabled", c.tcpEnabled);
    c.tcpAddress = str(j, "tcp_address", c.tcpAddress).trimmed();
    c.tcpPort = num(j, "tcp_port", c.tcpPort, 1, 65535);
    c.maxSessions = num(j, "max_sessions", c.maxSessions, 1, 16);
    c.idleMinutes = num(j, "idle_minutes", c.idleMinutes, 0, 1440);
    c.outputDelayMs = num(j, "output_delay_ms", c.outputDelayMs, 0, 5000);
    c.allowCompression = flag(j, "allow_compression", c.allowCompression);
    c.banner = str(j, "banner", c.banner);
    return c;
}


// ---- UiConfig ---------------------------------------------------------------------------------

QJsonObject UiConfig::toJson() const
{
    return {{QStringLiteral("theme"), theme}, {QStringLiteral("keep_screen_on"), keepScreenOn},
            {QStringLiteral("keep_running"), keepRunning}, {QStringLiteral("window_width"), windowWidth},
            {QStringLiteral("window_height"), windowHeight}, {QStringLiteral("last_profile"), lastProfile}};
}

UiConfig UiConfig::fromJson(const QJsonObject &j)
{
    UiConfig c;
    c.theme = oneOf(str(j, "theme"), {QStringLiteral("dark"), QStringLiteral("light"),
                                      QStringLiteral("red"), QStringLiteral("amber")});
    c.keepScreenOn = flag(j, "keep_screen_on", c.keepScreenOn);
    c.keepRunning = flag(j, "keep_running", c.keepRunning);
    c.windowWidth = qMax(0, j.value(QStringLiteral("window_width")).toInt());
    c.windowHeight = qMax(0, j.value(QStringLiteral("window_height")).toInt());
    c.lastProfile = str(j, "last_profile");
    return c;
}


// ---- Settings -------------------------------------------------------------------------------------

QJsonObject Settings::toJson() const
{
    QJsonArray profs;
    for (const Profile &p : profiles) profs.append(p.toJson());
    return {{QStringLiteral("station"), radio.station.toJson()},
            {QStringLiteral("modem"), radio.modem.toJson()},
            {QStringLiteral("link"), link.toJson()},
            {QStringLiteral("terminal"), terminal.toJson()},
            {QStringLiteral("profiles"), profs},
            {QStringLiteral("server"), server.toJson()},
            {QStringLiteral("ui"), ui.toJson()},
            {QStringLiteral("configured"), configured},
            {QStringLiteral("schema"), 1}};
}

Settings Settings::fromJson(const QJsonObject &json)
{
    Settings s;
    s.radio.station = StationConfig::fromJson(json.value(QStringLiteral("station")).toObject());
    s.radio.modem = ModemConfig::fromJson(json.value(QStringLiteral("modem")).toObject());
    s.link = LinkConfig::fromJson(json.value(QStringLiteral("link")).toObject());
    s.terminal = TerminalConfig::fromJson(json.value(QStringLiteral("terminal")).toObject());
    QStringList ids;
    for (const auto &v : json.value(QStringLiteral("profiles")).toArray()) {
        Profile p = Profile::fromJson(v.toObject());
        while (ids.contains(p.id)) p.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        ids << p.id;
        s.profiles << p;
    }
    s.server = ServerConfig::fromJson(json.value(QStringLiteral("server")).toObject());
    s.ui = UiConfig::fromJson(json.value(QStringLiteral("ui")).toObject());
    s.configured = json.value(QStringLiteral("configured")).toBool(false);
    return s;
}

const Profile *Settings::profile(const QString &id) const
{
    for (const Profile &p : profiles) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

QString Settings::configPath()
{
    return QDir(RadioConfig::configDir()).filePath(QStringLiteral("config.json"));
}

Settings Settings::load(const QString &pathIn)
{
    const QString path = pathIn.isEmpty() ? configPath() : pathIn;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return Settings();
    return fromJson(QJsonDocument::fromJson(file.readAll()).object());
}

bool Settings::save(const QString &pathIn, QString *error) const
{
    const QString path = pathIn.isEmpty() ? configPath() : pathIn;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    Settings copy = *this;
    copy.configured = true;
    file.write(QJsonDocument(copy.toJson()).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

QString Settings::clientKeyPath()
{
    return QDir(RadioConfig::configDir()).filePath(QStringLiteral("client_key"));
}

QString Settings::hostKeyPath()
{
    return QDir(RadioConfig::configDir()).filePath(QStringLiteral("server_host_key"));
}

QString Settings::knownServersPath()
{
    return QDir(RadioConfig::configDir()).filePath(QStringLiteral("known_servers"));
}

QString Settings::sshKnownHostsPath()
{
    return QDir(RadioConfig::configDir()).filePath(QStringLiteral("ssh_known_hosts"));
}
