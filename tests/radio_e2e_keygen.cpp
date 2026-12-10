/*
 * radio_e2e_keygen.cpp - writes a RadioSSH key pair and prints the public
 * line (scripts/run_radio_e2e.sh).
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Crypto.h"

#include <QCoreApplication>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 2) return 2;
    QString error;
    const crypto::KeyPair k = crypto::loadOrCreateKeyPair(QString::fromLocal8Bit(argv[1]), QStringLiteral("e2e"), &error);
    if (!k.isValid()) {
        std::fprintf(stderr, "%s\n", qPrintable(error));
        return 1;
    }
    std::printf("%s\n", qPrintable(crypto::publicKeyLine(k.publicKey, QStringLiteral("e2e"))));
    return 0;
}
