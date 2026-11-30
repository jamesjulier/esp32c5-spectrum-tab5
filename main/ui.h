// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// The screen: header, the every-band overview, the plot (trace over waterfall or density), the
// channel scorecard beside it and the touch controls. Chrome is MooncakeUI kit widgets; the
// plot and overview are drawn into RGB565 surfaces and composited as blits.
#pragma once

#include <cstdint>

#include "mooncake_ui/core/input.h"
#include "mooncake_ui/render/canvas.h"

namespace ui {

constexpr int16_t kW = 1280;
constexpr int16_t kH = 720;

bool Init();
// One finger: pointer down / move / up.
void OnInput(const mcui::core::InputEvent& event);
// Two fingers on the screen (pinch to zoom, both fingers to pan); End when they lift.
void OnTwoFinger(mcui::render::Point a, mcui::render::Point b);
void OnTwoFingerEnd();
void Update(uint32_t dt_ms, uint32_t now_ms);
bool NeedsRedraw();
void Render(mcui::render::Canvas& canvas);
void AfterFrame();  // the frame has been replayed: the arena it used may be reused

// For the console (tools/shot.py and testing without fingers).
void SetBand(int band);
void SetPane(int pane);  // 0 last 2 min, 1 last 10 min, 2 density
void SetDemo(bool on);
void SetWidth(int mhz);  // 5 GHz overlay channel width: 20, 40, 80 or 160
void ZoomChannel(int ch);  // 0 = full band
void Pinch(int16_t x0a, int16_t x1a, int16_t x0b, int16_t x1b);  // a simulated two-finger zoom
void Tap(int16_t x, int16_t y);

}  // namespace ui
