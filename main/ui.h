// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// The screen: header, the plot (trace + waterfall, density or channels), the channel strip and
// the touch controls. Chrome is MooncakeUI kit widgets; the plot is drawn into RGB565 surfaces
// and composited as blits.
#pragma once

#include <cstdint>

#include "mooncake_ui/core/input.h"
#include "mooncake_ui/render/canvas.h"

namespace ui {

constexpr int16_t kW = 1280;
constexpr int16_t kH = 720;

bool Init();
void OnInput(const mcui::core::InputEvent& event);
void Update(uint32_t dt_ms, uint32_t now_ms);
bool NeedsRedraw();
void Render(mcui::render::Canvas& canvas);
void AfterFrame();  // the frame has been replayed: the arena it used may be reused

// For the console (tools/shot.py and testing without fingers).
void SetBand(int band);
void SetView(int view);
void SetDemo(bool on);
void Tap(int16_t x, int16_t y);

}  // namespace ui
