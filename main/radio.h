// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// The ESP32-C5 on the Tab5's USB-A port: USB host, CDC-ACM, and ESP-SDR's serial protocol.
#pragma once

namespace radio {

// Starts the USB host stack and the radio task. The radio task finds the board, asks who it is
// (ID?), then sweeps the selected band for ever, or runs the demo scene when the model says so.
void Start();

}  // namespace radio
