// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// Going back to a launcher. When this app is installed into an OTA slot by a launcher that lives in
// the factory partition, the "Launcher" button selects the factory app again and restarts into it.
// Flashed on its own (the app is the factory app, or there is none), the button does not appear.
#pragma once

namespace launcher {

// True when a factory app partition exists and this app is not running from it.
bool Available();

// Selects the factory app as the boot partition and restarts. Returns only on failure.
void Return();

}  // namespace launcher
