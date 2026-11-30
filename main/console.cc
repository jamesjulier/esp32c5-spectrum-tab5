// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
#include "console.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <M5GFX.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "spectrum.h"
#include "ui.h"

namespace console {
namespace {

const char* TAG = "console";
QueueHandle_t s_cmds;
struct Cmd { char text[48]; };

void Out(const void* p, size_t n) { usb_serial_jtag_write_bytes(p, n, pdMS_TO_TICKS(1000)); }

void ConsoleTask(void*) {
  Cmd cmd{};
  int n = 0;
  for (;;) {
    uint8_t c;
    if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
    if (c != '\n' && c != '\r') {
      if (n < static_cast<int>(sizeof cmd.text) - 1) cmd.text[n++] = static_cast<char>(c);
      continue;
    }
    if (n == 0) continue;
    cmd.text[n] = 0;
    n = 0;
    xQueueSend(s_cmds, &cmd, 0);
  }
}

// RGB565 to RGB888, row by row, base64 in 480-byte pieces (one line each).
void Shot(const mcui::render::Surface& f, int step) {
  const int w = f.width / step, h = f.height / step;
  esp_log_level_set("*", ESP_LOG_NONE);  // nothing may interleave with the picture
  char hdr[48];
  const int hn = snprintf(hdr, sizeof hdr, "\nSHOT-BEGIN %d %d\n", w, h);
  Out(hdr, hn);
  static uint8_t pend[480 + 3 * 1280];
  static unsigned char line[700];
  size_t have = 0;
  const auto flush = [&](bool all) {
    size_t off = 0;
    while (have - off >= 480 || (all && have > off)) {
      const size_t chunk = (have - off) < 480 ? (have - off) : 480;
      size_t len = 0;
      mbedtls_base64_encode(line, sizeof line - 2, &len, pend + off, chunk);
      line[len++] = '\n';
      Out(line, len);
      off += chunk;
    }
    memmove(pend, pend + off, have - off);
    have -= off;
  };
  for (int y = 0; y < h; y++) {
    const uint16_t* row = f.RowPtr(static_cast<int16_t>(y * step));
    for (int x = 0; x < w; x++) {
      const uint16_t p = row[x * step];
      uint8_t* d = pend + have;
      d[0] = static_cast<uint8_t>(((p >> 11) & 0x1F) * 255 / 31);
      d[1] = static_cast<uint8_t>(((p >> 5) & 0x3F) * 255 / 63);
      d[2] = static_cast<uint8_t>((p & 0x1F) * 255 / 31);
      have += 3;
      if (have >= 480) flush(false);
    }
  }
  flush(true);
  Out("SHOT-END\n", 9);
  esp_log_level_set("*", ESP_LOG_INFO);
}

// The Tab5's USB-A 5 V supply: PI4IOE5V6408 at 0x44 (I2C port 1, as M5GFX set it up), output
// register 0x05, bit 3 (USB5V_EN). Switching it off and on is the same as unplugging the board.
void UsbPower(bool on) {
  constexpr int kPort = 1, kAddr = 0x44, kOut = 0x05, kBit = 1 << 3;
  const auto before = lgfx::i2c::readRegister8(kPort, kAddr, kOut, 100000);
  if (on) lgfx::i2c::bitOn(kPort, kAddr, kOut, kBit, 100000);
  else lgfx::i2c::bitOff(kPort, kAddr, kOut, kBit, 100000);
  const auto after = lgfx::i2c::readRegister8(kPort, kAddr, kOut, 100000);
  ESP_LOGI(TAG, "USB-A 5 V %s (out reg 0x%02x -> 0x%02x)", on ? "on" : "off",
           before.has_value() ? before.value() : 0xFFu, after.has_value() ? after.value() : 0xFFu);
}

void Stats() {
  spec::Lock();
  const auto& m = spec::M();
  ESP_LOGI(TAG, "link=%d board=\"%s\" band=%d sweeps_total=%u demo=%d paused=%d", static_cast<int>(m.link),
           m.board, m.band, static_cast<unsigned>(m.sweep_count_total), m.demo, m.paused);
  spec::Unlock();
}

}  // namespace

void Start() {
  s_cmds = xQueueCreate(8, sizeof(Cmd));
  usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
  cfg.tx_buffer_size = 16384;
  cfg.rx_buffer_size = 512;
  if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
    ESP_LOGW(TAG, "USB serial driver not installed: no console");
    return;
  }
  usb_serial_jtag_vfs_use_driver();
  xTaskCreate(ConsoleTask, "console", 4096, nullptr, 2, nullptr);
}

void Poll(const mcui::render::Surface& frame) {
  Cmd cmd;
  while (s_cmds && xQueueReceive(s_cmds, &cmd, 0) == pdTRUE) {
    const char* t = cmd.text;
    if (!strcmp(t, "shot")) Shot(frame, 1);
    else if (!strcmp(t, "shot2")) Shot(frame, 2);
    else if (!strncmp(t, "band ", 5)) ui::SetBand(atoi(t + 5));
    else if (!strncmp(t, "pane ", 5)) ui::SetPane(atoi(t + 5));
    else if (!strncmp(t, "width ", 6)) ui::SetWidth(atoi(t + 6));
    else if (!strncmp(t, "zoom ", 5)) ui::ZoomChannel(atoi(t + 5));
    else if (!strncmp(t, "pinch ", 6)) {
      int a = 0, b = 0, c = 0, d = 0;
      if (sscanf(t + 6, "%d %d %d %d", &a, &b, &c, &d) == 4)
        ui::Pinch(static_cast<int16_t>(a), static_cast<int16_t>(b), static_cast<int16_t>(c), static_cast<int16_t>(d));
    }
    else if (!strcmp(t, "usb off")) UsbPower(false);
    else if (!strcmp(t, "usb on")) UsbPower(true);
    else if (!strcmp(t, "demo on")) ui::SetDemo(true);
    else if (!strcmp(t, "demo off")) ui::SetDemo(false);
    else if (!strncmp(t, "tap ", 4)) {
      int x = 0, y = 0;
      if (sscanf(t + 4, "%d %d", &x, &y) == 2) ui::Tap(static_cast<int16_t>(x), static_cast<int16_t>(y));
    } else if (!strcmp(t, "stats")) Stats();
    else ESP_LOGW(TAG, "unknown command: %s", t);
  }
}

}  // namespace console
