/*
 * ModemRuntime.cpp - what the embedded modem needs before it starts.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ModemRuntime.h"
#include "ModemConfigFile.h"
#include "RadioConfig.h"
#include "Settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

namespace modemruntime {

QString prepareDataFolder()
{
    const QString dir = QDir(RadioConfig::dataDir()).filePath(QStringLiteral("direwolf-data"));
    if (!QDir().mkpath(dir)) return QString();
    for (const QString &name : {QStringLiteral("tocalls.yaml"), QStringLiteral("symbols-new.txt")}) {
        const QString target = QDir(dir).filePath(name);
        QFile source(QStringLiteral(":/direwolf-data/") + name);
        if (!source.exists()) continue;
        if (QFileInfo(target).size() == source.size()) continue;
        QFile::remove(target);
        if (source.copy(target)) QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
    }
    QDir::setCurrent(dir);
    return dir;
}

QString configFileFor(const Settings &s, QString *error)
{
    const ModemConfig &m = s.radio.modem;
    if (m.ownFile) {
        if (!QFileInfo(m.configFile).isFile()) {
            if (error) *error = QStringLiteral("direwolf.conf not found: %1").arg(m.configFile);
            return QString();
        }
        return m.configFile;
    }
    return modemconf::writeGenerated(modemconf::userPath(), s.radio.myCall(), m, error, s.link.confText());
}

} // namespace modemruntime
