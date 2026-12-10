/*
 * ModemRuntime.h - what the embedded modem needs before it starts.
 *
 * Dire Wolf looks for its data files (tocalls.yaml, symbols-new.txt) in the
 * current directory: they are compiled into the program and written to the
 * application data folder, which becomes the current directory, the same
 * way on every platform (from AX25Chess).
 *
 * The direwolf.conf it loads is either generated from the settings (modem
 * and AX.25 link parameters) or the operator's own file.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <QString>

struct Settings;

namespace modemruntime {

// Write the data files and make their folder the current directory.
// Returns the folder, empty on failure.
QString prepareDataFolder();

// The direwolf.conf to start the modem with: the operator's own file, or
// the generated one, written now.  Empty with error set on failure.
QString configFileFor(const Settings &settings, QString *error = nullptr);

} // namespace modemruntime
