// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// USB host + CDC-ACM to the ESP32-C5, and ESP-SDR's serial protocol, as the CardputerZero app
// and the browser viewer speak it:
//   SYNC <nonce>              echoed back, puts the stream in step
//   INFO                      one line about the firmware
//   ID?                       "ID <MAC> <board name>" on esp32c5-spectrum builds
//   BANDWIDTH 0 / DC 1 / GAIN HARDWARE
//   FREQ <centre MHz>         "OK ..."
//   SPEC 50 1 1 0 0 1024      "SPEC ..." then SPC1 frames (28-byte header, 1024 power codes of
//                             2 x dB, CRC32), then a "SPECEND" line. Any byte stops a stream.
// DTR and RTS stay low: on the C5's USB Serial/JTAG they reset the chip.
#include "radio.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <cstdio>
#include <cstring>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "spectrum.h"
#include "usb/cdc_acm_host.h"
#include "usb/usb_host.h"

namespace radio {
namespace {

const char* TAG = "radio";
constexpr size_t kFrameSize = 28 + spec::kFftN + 4;

StreamBufferHandle_t s_rx;
volatile bool s_gone = false;
volatile uint32_t s_dropped = 0;

struct Conn {
  cdc_acm_dev_hdl_t dev = nullptr;
  uint8_t buf[16384];
  size_t len = 0;
};
EXT_RAM_BSS_ATTR Conn s_conn;

void SetStatus(spec::Link link, const char* board, const char* status) {
  spec::Lock();
  auto& m = spec::M();
  m.link = link;
  if (board) snprintf(m.board, sizeof m.board, "%s", board);
  if (status) snprintf(m.status, sizeof m.status, "%s", status);
  m.link_version++;
  spec::Unlock();
}

void UsbLibTask(void*) {
  for (;;) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
  }
}

bool OnRx(const uint8_t* data, size_t len, void*) {
  if (xStreamBufferSend(s_rx, data, len, 0) != len) s_dropped = s_dropped + 1;
  return true;
}

void OnEvent(const cdc_acm_host_dev_event_data_t* ev, void*) {
  if (ev->type == CDC_ACM_HOST_DEVICE_DISCONNECTED) s_gone = true;
}

bool Fill(Conn& c, int timeout_ms) {
  if (s_gone) return false;
  if (timeout_ms < 0) timeout_ms = 0;
  if (c.len >= sizeof c.buf) c.len = 0;  // lost our place: start again
  // Wait in short steps so an unplugged board is noticed at once, not at the end of a timeout.
  const uint64_t end = spec::NowMs() + timeout_ms;
  for (;;) {
    const int64_t rem = static_cast<int64_t>(end - spec::NowMs());
    const size_t n = xStreamBufferReceive(s_rx, c.buf + c.len, sizeof c.buf - c.len,
                                          pdMS_TO_TICKS(std::clamp<int64_t>(rem, 0, 50)));
    c.len += n;
    if (n > 0) return true;
    if (s_gone || rem <= 0) return false;
  }
}

bool WriteLine(Conn& c, const char* cmd) {
  if (s_gone) return false;
  char line[96];
  const int n = snprintf(line, sizeof line, "%s\n", cmd);
  return cdc_acm_host_data_tx_blocking(c.dev, reinterpret_cast<const uint8_t*>(line), n, 500) == ESP_OK;
}

void Drop(Conn& c, size_t n) {
  memmove(c.buf, c.buf + n, c.len - n);
  c.len -= n;
}

bool ReadLine(Conn& c, char* out, size_t cap, int timeout_ms) {
  const uint64_t deadline = spec::NowMs() + timeout_ms;
  for (;;) {
    for (size_t i = 0; i < c.len; i++) {
      if (c.buf[i] != '\n') continue;
      size_t n = i < cap - 1 ? i : cap - 1;
      memcpy(out, c.buf, n);
      out[n] = 0;
      if (n > 0 && out[n - 1] == '\r') out[n - 1] = 0;
      Drop(c, i + 1);
      return true;
    }
    const int64_t rem = static_cast<int64_t>(deadline - spec::NowMs());
    if (rem <= 0 || s_gone) return false;
    Fill(c, static_cast<int>(rem));
  }
}

bool Sync(Conn& c, int total_ms) {
  char expected[40], line[200];
  snprintf(expected, sizeof expected, "SYNC %u", static_cast<unsigned>(spec::NowMs() % 1000000000ULL));
  const uint64_t end = spec::NowMs() + total_ms;
  while (spec::NowMs() < end && !s_gone) {
    if (!WriteLine(c, expected)) return false;
    uint64_t round_end = spec::NowMs() + 800;
    if (round_end > end) round_end = end;
    while (spec::NowMs() < round_end) {
      if (!ReadLine(c, line, sizeof line, static_cast<int>(round_end - spec::NowMs()))) break;
      if (strcmp(line, expected) == 0) return true;
    }
  }
  return false;
}

int IndexOfSpc1(const uint8_t* b, size_t n) {
  for (size_t i = 0; i + 3 < n; i++)
    if (b[i] == 'S' && b[i + 1] == 'P' && b[i + 2] == 'C' && b[i + 3] == '1') return static_cast<int>(i);
  return -1;
}

// One spectrum at `centre` MHz: the mean power over the frames of a 50 ms capture.
bool Capture(Conn& c, unsigned centre, uint8_t* out) {
  char cmd[48], line[200];
  snprintf(cmd, sizeof cmd, "FREQ %u", centre);
  if (!WriteLine(c, cmd)) return false;
  if (!ReadLine(c, line, sizeof line, 2000) || strncmp(line, "OK", 2) != 0) return false;
  snprintf(cmd, sizeof cmd, "SPEC 50 1 1 0 0 %d", spec::kFftN);
  if (!WriteLine(c, cmd)) return false;
  if (!ReadLine(c, line, sizeof line, 2000) || strncmp(line, "SPEC ", 5) != 0) return false;

  static float sum[spec::kFftN];
  memset(sum, 0, sizeof sum);
  int frames = 0;
  const uint64_t deadline = spec::NowMs() + 2500;
  const auto remaining = [&] { return static_cast<int>(static_cast<int64_t>(deadline - spec::NowMs())); };
  for (;;) {
    while (c.len < 4)
      if (remaining() <= 0 || (!Fill(c, remaining()) && (s_gone || remaining() <= 0))) return false;
    if (memcmp(c.buf, "SPC1", 4) == 0) {
      while (c.len < kFrameSize)
        if (remaining() <= 0 || (!Fill(c, remaining()) && (s_gone || remaining() <= 0))) return false;
      const uint8_t* codes = c.buf + 28;
      for (int i = 0; i < spec::kFftN; i++) sum[i] += powf(10.0f, codes[i] / 20.0f);
      Drop(c, kFrameSize);
      frames++;
      continue;
    }
    // Text: SPECEND ends the capture. Anything else that is not a frame is skipped up to the
    // next frame or line, never read as one.
    const int sp = IndexOfSpc1(c.buf, c.len);
    int nl = -1;
    for (size_t i = 0; i < c.len; i++)
      if (c.buf[i] == '\n') { nl = static_cast<int>(i); break; }
    if (nl >= 0 && (sp < 0 || nl < sp)) {
      if (!ReadLine(c, line, sizeof line, 500)) return false;
      if (strncmp(line, "SPECEND", 7) == 0) break;
    } else if (sp > 0) {
      Drop(c, sp);
    } else if (remaining() <= 0 || (!Fill(c, remaining()) && (s_gone || remaining() <= 0))) {
      return false;
    }
  }
  if (frames == 0) return false;
  for (int i = 0; i < spec::kFftN; i++) {
    const int code = static_cast<int>(20.0f * log10f(sum[i] / frames) + 0.5f);
    out[i] = static_cast<uint8_t>(code < 0 ? 0 : code > 255 ? 255 : code);
  }
  return true;
}

void CloseDevice(Conn& c) {
  if (c.dev) cdc_acm_host_close(c.dev);
  c.dev = nullptr;
  c.len = 0;
  xStreamBufferReset(s_rx);
}

// Opens the first CDC-ACM device on the port, if one is there within `timeout_ms`.
bool OpenDevice(Conn& c, int timeout_ms) {
  cdc_acm_host_device_config_t cfg = {};
  cfg.connection_timeout_ms = timeout_ms;
  cfg.out_buffer_size = 512;
  cfg.in_buffer_size = 4096;
  cfg.event_cb = OnEvent;
  cfg.data_cb = OnRx;
  s_gone = false;
  xStreamBufferReset(s_rx);
  if (cdc_acm_host_open(CDC_HOST_ANY_VID, CDC_HOST_ANY_PID, 0, &cfg, &c.dev) != ESP_OK) {
    c.dev = nullptr;
    return false;
  }
  c.len = 0;
  cdc_acm_line_coding_t lc = {.dwDTERate = 2000000, .bCharFormat = 0, .bParityType = 0, .bDataBits = 8};
  cdc_acm_host_line_coding_set(c.dev, &lc);
  cdc_acm_host_set_control_line_state(c.dev, false, false);  // never reset the C5
  return true;
}

// Finds out who the board is and gets it ready to sweep. False if it never answered.
bool Handshake(Conn& c) {
  SetStatus(spec::Link::kConnecting, nullptr, "Board found. Talking to it...");
  vTaskDelay(pdMS_TO_TICKS(300));
  c.len = 0;
  xStreamBufferReset(s_rx);
  if (!Sync(c, 5000)) return false;
  char line[200];
  WriteLine(c, "INFO");
  if (ReadLine(c, line, sizeof line, 2000)) ESP_LOGI(TAG, "INFO: %s", line);
  char board[64] = "ESP32-C5";
  WriteLine(c, "ID?");
  if (ReadLine(c, line, sizeof line, 1200) && strncmp(line, "ID ", 3) == 0 && strlen(line) > 21) {
    snprintf(board, sizeof board, "%.63s", line + 21);
    ESP_LOGI(TAG, "%s", line);
  } else if (!Sync(c, 2000)) {
    return false;  // stock ESP-SDR does not answer ID?; SYNC puts the stream back in step
  }
  for (const char* cmd : {"BANDWIDTH 0", "DC 1", "GAIN HARDWARE"}) {
    WriteLine(c, cmd);
    ReadLine(c, line, sizeof line, 1500);
  }
  spec::Lock();
  auto& m = spec::M();
  m.link = spec::Link::kConnected;
  m.demo = false;  // a real board wins over the demo
  snprintf(m.board, sizeof m.board, "%s", board);
  snprintf(m.status, sizeof m.status, "%s", board);
  m.link_version++;
  spec::ResetLocked();
  spec::Unlock();
  ESP_LOGI(TAG, "connected: %s", board);
  return true;
}

struct SweepPlan {
  int band_idx;
  spec::Band band;
  uint32_t gen;
  bool paused, demo;
};

SweepPlan Plan() {
  spec::Lock();
  const auto& m = spec::M();
  SweepPlan p{m.band % spec::kBandCount, spec::CurrentBand(), m.generation, m.paused, m.demo};
  spec::Unlock();
  return p;
}

bool Fresh(uint32_t gen) {
  spec::Lock();
  const bool ok = spec::M().generation == gen && !spec::M().paused;
  spec::Unlock();
  return ok;
}

void Fold(const SweepPlan& p, unsigned k, unsigned centre, const uint8_t* codes) {
  spec::Lock();
  if (spec::M().generation == p.gen) spec::FoldSegmentLocked(p.band, k, centre, codes);
  spec::Unlock();
}

void Finish(const SweepPlan& p) {
  spec::Lock();
  if (spec::M().generation == p.gen) spec::FinishSweepLocked(p.band);
  spec::Unlock();
}

// The overview: after each sweep of the band on screen, one slice of another band, round
// robin, so the strip above the plot shows every band without stopping the live one.
int s_ov_band = 0, s_ov_seg = 0;
uint64_t s_ov_cycle_t0 = 0;

bool NextOverview(int current, int* band, unsigned* centre) {
  for (int tries = 0; tries < 2 * spec::kBandCount; tries++) {
    if (s_ov_band == current || s_ov_seg >= spec::BandSegs(spec::kBands[s_ov_band])) {
      s_ov_band = (s_ov_band + 1) % spec::kBandCount;
      s_ov_seg = 0;
      if (s_ov_band == 0) {
        const uint64_t now = spec::NowMs();
        if (s_ov_cycle_t0) ESP_LOGI(TAG, "overview: every band refreshed in %.1f s", (now - s_ov_cycle_t0) / 1000.0);
        s_ov_cycle_t0 = now;
      }
      continue;
    }
    *band = s_ov_band;
    *centre = spec::SegCentre(spec::kBands[s_ov_band], s_ov_seg++);
    return true;
  }
  return false;
}

void FoldOverview(int band, unsigned centre, const uint8_t* codes) {
  spec::Lock();
  spec::FoldOverviewLocked(band, centre, codes);
  spec::Unlock();
}

void DemoSweep(const SweepPlan& p) {
  static uint8_t codes[spec::kFftN];
  const unsigned segs = (p.band.end - p.band.start + spec::kSegMhz - 1) / spec::kSegMhz;
  for (unsigned k = 0; k < segs; k++) {
    const unsigned centre = p.band.start + spec::kSegMhz / 2 + k * spec::kSegMhz;
    spec::DemoSegment(centre, codes);
    vTaskDelay(pdMS_TO_TICKS(28));
    Fold(p, k, centre, codes);
  }
  Finish(p);
  int ob;
  unsigned oc;
  if (NextOverview(p.band_idx, &ob, &oc)) {
    spec::DemoSegment(oc, codes);
    vTaskDelay(pdMS_TO_TICKS(28));
    FoldOverview(ob, oc, codes);
  }
}

void RadioTask(void*) {
  Conn& c = s_conn;
  static uint8_t codes[spec::kFftN];
  uint64_t stat_t0 = spec::NowMs();
  uint32_t stat_sweeps = 0;
  for (;;) {
    if (c.dev == nullptr) {
      const bool demo = Plan().demo;
      if (!demo) SetStatus(spec::Link::kSearching, "", "Waiting for a board on the USB-A port");
      if (OpenDevice(c, demo ? 50 : 1000)) {
        // A board plugged in (or powered with the Tab5) may still be starting: try a few times
        // before saying it is not answering.
        bool ok = false;
        for (int attempt = 0; attempt < 6 && !ok && !s_gone; attempt++) {
          ok = Handshake(c);
          if (!ok) {
            ESP_LOGW(TAG, "board not answering (attempt %d)", attempt + 1);
            if (attempt >= 3)
              SetStatus(spec::Link::kConnecting, "",
                        "The board is not answering. Is it running the esp32c5-spectrum firmware?");
            vTaskDelay(pdMS_TO_TICKS(1000));
          }
        }
        if (!ok) {
          CloseDevice(c);
          SetStatus(spec::Link::kSearching, "",
                    "The board is not answering. Is it running the esp32c5-spectrum firmware? Unplug it and try again.");
          vTaskDelay(pdMS_TO_TICKS(2000));
        }
      } else if (demo) {
        const auto p = Plan();
        if (p.paused) vTaskDelay(pdMS_TO_TICKS(80));
        else DemoSweep(p);
        SetStatus(spec::Link::kDemo, "Demo", nullptr);
      }
      continue;
    }

    if (s_gone) {
      ESP_LOGI(TAG, "board unplugged");
      CloseDevice(c);
      spec::Lock();
      spec::ResetLocked();  // clear the trace and history: they belong to the board that left
      spec::Unlock();
      SetStatus(spec::Link::kSearching, "", "Board unplugged. Waiting for a board on the USB-A port");
      continue;
    }

    const SweepPlan p = Plan();
    if (p.paused) {
      vTaskDelay(pdMS_TO_TICKS(80));
      continue;
    }
    const unsigned segs = spec::BandSegs(p.band);
    bool ok = true;
    for (unsigned k = 0; k < segs && ok; k++) {
      if (!Fresh(p.gen)) { ok = false; break; }
      const unsigned centre = p.band.start + spec::kSegMhz / 2 + k * spec::kSegMhz;
      if (!Capture(c, centre, codes)) {
        if (s_gone) { ok = false; break; }
        ESP_LOGW(TAG, "capture at %u failed, re-syncing", centre);
        WriteLine(c, "");  // any byte stops a SPEC stream
        vTaskDelay(pdMS_TO_TICKS(150));
        c.len = 0;
        xStreamBufferReset(s_rx);
        if (!Sync(c, 2000) || !Capture(c, centre, codes)) {
          ESP_LOGW(TAG, "lost the board");
          CloseDevice(c);
          ok = false;
          break;
        }
      }
      Fold(p, k, centre, codes);
    }
    if (ok) {
      Finish(p);
      stat_sweeps++;
      int ob;
      unsigned oc;
      if (NextOverview(p.band_idx, &ob, &oc) && Fresh(p.gen)) {
        if (Capture(c, oc, codes)) FoldOverview(ob, oc, codes);
      }
    }
    const uint64_t now = spec::NowMs();
    if (now - stat_t0 >= 10000) {
      ESP_LOGI(TAG, "band=%s sweeps/s=%.2f rx_dropped=%u", p.band.name,
               stat_sweeps * 1000.0 / (now - stat_t0), static_cast<unsigned>(s_dropped));
      stat_t0 = now;
      stat_sweeps = 0;
    }
  }
}

}  // namespace

void Start() {
  s_rx = xStreamBufferCreate(32768, 1);
  usb_host_config_t host = {};
  host.intr_flags = ESP_INTR_FLAG_LEVEL1;
  ESP_ERROR_CHECK(usb_host_install(&host));
  xTaskCreate(UsbLibTask, "usb_lib", 4096, nullptr, 10, nullptr);
  ESP_ERROR_CHECK(cdc_acm_host_install(nullptr));
  xTaskCreate(RadioTask, "radio", 8192, nullptr, 5, nullptr);
  ESP_LOGI(TAG, "USB host up, waiting for a board");
}

}  // namespace radio
