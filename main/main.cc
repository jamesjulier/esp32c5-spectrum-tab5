// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// esp32c5-spectrum for the M5Stack Tab5 (ESP32-P4, 1280 x 720 landscape).
//
// Plug an ESP32-C5 board running esp32c5-spectrum firmware into the Tab5's USB-A port and see
// the live 2.4 and 5 GHz spectrum. Radio backend: ESP-SDR by Florian Euchner (ESPARGOS),
// GPL-3.0. Levels are dB above the noise floor, never dBm. Receive only: nothing transmits.
//
// The frame loop follows MooncakeUI's Tab5 example host: a direct PSRAM framebuffer, dirty
// rectangles, rotated onto the DSI scanout buffer by the PPA.
#include <algorithm>
#include <cinttypes>

#include "console.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "radio.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "spectrum.h"
#include "tab5_display.h"
#include "ui.h"

namespace {

const char* TAG = "main";
constexpr uint8_t kRotation = 1;  // landscape, 1280 x 720

void Run(tab5::Tab5DisplayBackend& backend) {
  using namespace mcui;
  const auto caps = backend.Caps();
  if (caps.width != ui::kW || caps.height != ui::kH) {
    ESP_LOGE(TAG, "unexpected screen %dx%d", caps.width, caps.height);
    return;
  }
  // In PSRAM: internal RAM is short on the P4 and the lists are large.
  EXT_RAM_BSS_ATTR static render::StaticDisplayList<768> current;
  EXT_RAM_BSS_ATTR static render::StaticDisplayList<768> history;
  auto& list = current.List();
  render::SoftwareRasterizer rasterizer;
  render::CompositorConfig config{};
  config.mode = render::RenderMode::kDirectBuffer;
  config.primary_surface = backend.FrameSurface();
  config.prev_cmd_storage = history.List().MutableData();
  config.prev_cmd_capacity = history.List().Capacity();
  config.dirty_config.full_frame_threshold_percent = 85;
  render::Compositor compositor(backend, rasterizer, config);

  const bool touch = backend.has_touch();
  ESP_LOGI(TAG, "touch %s", touch ? "ready" : "unavailable");
  uint32_t last_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000), last_touch_ms = last_ms;
  render::Point touch_pos{};
  bool touched = false, two = false;
  int64_t stat_t0 = esp_timer_get_time(), render_us = 0, present_us = 0;
  uint32_t frames = 0, dirty_px = 0;
  for (;;) {
    const auto now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    if (touch && now_ms - last_touch_ms >= 8) {
      last_touch_ms = now_ms;
      render::Point pts[2];
      const int n = backend.ReadTouches(pts, 2);
      if (n >= 2) {
        // Two fingers: zoom and pan. One finger left over afterwards is ignored until it lifts.
        ui::OnTwoFinger(pts[0], pts[1]);
        two = true;
      } else if (two) {
        if (n == 0) {
          ui::OnTwoFingerEnd();
          two = false;
          touched = false;
        }
      } else {
        const bool down = n == 1;
        const render::Point p = pts[0];
        if (down && (!touched || p.x != touch_pos.x || p.y != touch_pos.y)) {
          ui::OnInput({.type = touched ? core::InputEventType::kPointerMove : core::InputEventType::kPointerDown,
                       .timestamp_ms = now_ms, .pos = p});
          touch_pos = p;
        } else if (!down && touched) {
          ui::OnInput({.type = core::InputEventType::kPointerUp, .timestamp_ms = now_ms, .pos = touch_pos});
        }
        touched = down;
      }
    }
    ui::Update(now_ms - last_ms, now_ms);
    last_ms = now_ms;
    if (ui::NeedsRedraw()) {
      const int64_t t0 = esp_timer_get_time();
      render::Canvas canvas(list, {0, 0, caps.width, caps.height});
      ui::Render(canvas);
      const auto stats = compositor.RenderFrameSwap(list);
      ui::AfterFrame();
      const int64_t dt = esp_timer_get_time() - t0;
      if (!backend.present_ok()) {
        ESP_LOGE(TAG, "display submission failed");
        return;
      }
      if (stats.status != render::RenderStatus::kOk && stats.status != render::RenderStatus::kIdle) {
        ESP_LOGE(TAG, "render failed: %d", static_cast<int>(stats.status));
      }
      if (stats.status == render::RenderStatus::kOk) {
        frames++;
        present_us += backend.present_us();
        render_us += dt - backend.present_us();
        dirty_px += stats.dirty_pixels;
      }
    }
    console::Poll(backend.FrameSurface());
    const int64_t now_us = esp_timer_get_time();
    if (now_us - stat_t0 >= 5'000'000) {
      const uint32_t d = frames ? frames : 1;
      ESP_LOGI(TAG, "fps=%.1f render_us=%" PRId64 " present_us=%" PRId64 " dirty_px=%" PRIu32 " free_psram=%u free_int=%u",
               frames * 1e6 / (now_us - stat_t0), render_us / d, present_us / d, dirty_px / d,
               static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
               static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
      stat_t0 = now_us;
      frames = 0;
      render_us = present_us = 0;
      dirty_px = 0;
    }
    vTaskDelay(1);
  }
}

}  // namespace

extern "C" void app_main() {
  ESP_LOGI(TAG, "esp32c5-spectrum-tab5 %s", esp_app_get_description()->version);
  console::Start();
  spec::Init();
  static tab5::Tab5DisplayBackend backend;  // M5GFX init also switches on the USB-A 5 V supply
  if (!backend.Init(kRotation)) {
    ESP_LOGE(TAG, "display init failed");
    return;
  }
  if (!ui::Init()) return;
  radio::Start();
  Run(backend);
}
