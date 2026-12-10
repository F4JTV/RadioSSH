/*
 * Callsign.h - callsigns the way the AX.25 link layer writes them.
 *
 * Upper case, base call of one to six letters and digits, SSID 1-15 after a
 * dash, and no "-0": Dire Wolf reports "F4ABC", never "F4ABC-0", so every
 * comparison goes through normalize().
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace callsign {

inline QString normalize(const QString &in)
{
    QString c = in.trimmed().toUpper();
    if (c.endsWith(QLatin1String("-0"))) c.chop(2);
    return c;
}

inline bool isValid(const QString &in)
{
    static const QRegularExpression re(QStringLiteral("^[A-Z0-9]{1,6}(-([1-9]|1[0-5]))?$"));
    return re.match(normalize(in)).hasMatch();
}

inline QString base(const QString &in)
{
    const QString c = normalize(in);
    const int dash = c.indexOf(QLatin1Char('-'));
    return dash < 0 ? c : c.left(dash);
}

// A pattern is a callsign ("F4ABC-7"), a base call with any SSID
// ("F4ABC-*"), or "*" for anyone.
inline bool matches(const QString &pattern, const QString &call)
{
    const QString p = pattern.trimmed().toUpper();
    const QString c = normalize(call);
    if (p.isEmpty()) return false;
    if (p == QLatin1String("*")) return true;
    if (p.endsWith(QLatin1String("-*"))) return base(c) == p.left(p.size() - 2);
    return normalize(p) == c;
}

inline bool matchesAny(const QStringList &patterns, const QString &call)
{
    for (const QString &p : patterns) {
        if (matches(p, call)) return true;
    }
    return false;
}

// "WIDE1-1, F1ABC" -> "WIDE1-1,F1ABC"; invalid entries are dropped.
inline QString normalizePath(const QString &path)
{
    QStringList out;
    const QStringList parts = path.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        const QString c = normalize(p);
        if (isValid(c)) out << c;
    }
    return out.join(QLatin1Char(','));
}

} // namespace callsign
