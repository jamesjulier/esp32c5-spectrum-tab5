// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// A small command console on the Tab5's own USB-C port (USB Serial/JTAG), for screenshots and
// for driving the screen without touching it. One command per line:
//   shot            the screen as base64 RGB888 between SHOT-BEGIN <w> <h> and SHOT-END
//   shot2           the same at half size
//   band <0-3>      2.4 GHz, 5 GHz ch 36-64, ch 100-144, ch 149-165
//   pane <0-2>      lower pane: last 2 min, last 10 min, density
//   width <MHz>     5 GHz channel overlay width: 20, 40, 80, 160
//   zoom <ch>       zoom to a channel (0: full band)
//   pinch a b c d   two fingers on the trace moving from x=a,b to x=c,d
//   tap <x> <y>     a tap at screen coordinates
//   demo <on|off>   the demo scene
//   usb <on|off>    power to the USB-A port (to test unplugging without hands)
//   stats           frame and sweep rates
// tools/shot.py speaks it. Commands run on the UI task, between frames.
#pragma once

#include "mooncake_ui/render/surface.h"

namespace console {

void Start();
// Runs any commands that came in. `frame` is the screen as the last frame left it.
void Poll(const mcui::render::Surface& frame);

}  // namespace console
