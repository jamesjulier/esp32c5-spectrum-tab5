// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// The spectrum model: bands, the per-column trace, peak hold, waterfall history, density and the
// channel scorecard. Ported from esp32c5-spectrum-cardputer (main.c). Levels are dB above the
// noise floor, never dBm: ESP-SDR's gain is not calibrated.
#pragma once

#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace spec {

constexpr int kFftN = 1024;        // FFT points per capture (ESP-SDR MAX_FFT)
constexpr int kSegMhz = 32;        // each capture is used over its central 32 MHz
constexpr int kDcMaskBins = 6;     // bins either side of DC replaced by their neighbours' mean
constexpr int kRangeDb = 48;       // trace scale: noise floor to +48 dB
constexpr int kPadDb = 4;          // and 4 dB below the floor
constexpr int kGreenDb = 36;       // colour ramp is fully green at +36 dB
constexpr int kFloorCode = 80;     // the noise floor sits at power code 80 (codes are 2 x dB)
constexpr int kBusyDb = 6;         // a column is "busy" at +6 dB or more
constexpr int kLev = kRangeDb + kPadDb;
constexpr int kMaxSegs = 8;
constexpr int kMaxCh = 48;

constexpr int kCols = 1200;        // one column per screen pixel across the plot
constexpr int kWfRows = 200;       // waterfall history rows (one every 500 ms: 100 s)

struct Band {
  const char* name;        // "2.4 GHz"
  const char* short_name;  // for the band switch
  unsigned start, end;     // MHz
  unsigned ch_first, ch_last, ch_step, ch_label_every;
  unsigned ch_base_mhz;    // channel centre = base + 5 * ch
};

extern const Band kBands[];
constexpr int kBandCount = 4;

enum class View : uint8_t { kLive = 0, kDensity = 1, kChannels = 2 };
enum class Link : uint8_t { kSearching = 0, kConnecting = 1, kConnected = 2, kDemo = 3 };

// Everything below is shared between the radio task and the UI task. Hold Lock() to touch it.
struct Model {
  // settings (UI writes, radio reads)
  int band = 0;
  bool peak_on = true;
  bool paused = false;
  bool demo = false;
  uint32_t generation = 1;   // bumped on every reset; a sweep from an older generation is dropped

  // link
  Link link = Link::kSearching;
  char board[64] = "";
  char status[128] = "";      // what the link is doing, for the waiting screen
  uint32_t link_version = 0;

  // measurements
  bool has_data = false;
  uint8_t col[kCols];        // this sweep, per column, power code relative to the floor
  uint8_t shown[kCols];      // short average of col (what the trace draws)
  uint8_t peak[kCols];
  float avg_lin[kCols];
  float seg_floor[kMaxSegs];
  float row_sum[kCols];
  int row_n = 0;
  uint64_t row_t0_ms = 0;
  uint8_t* wf = nullptr;     // [kWfRows][kCols] heat 0..255, ring buffer, row wf_head is newest
  int wf_head = 0;
  int wf_rows = 0;
  uint32_t wf_version = 0;
  uint32_t* dens = nullptr;  // [kCols][kLev]
  uint32_t sweeps = 0;
  int8_t ch_busy[kMaxCh];
  uint32_t ch_hot[kMaxCh];
  uint32_t ch_total[kMaxCh];
  uint32_t data_version = 0; // bumped on every finished sweep

  // stats
  uint32_t sweep_count_total = 0;
};

Model& M();
void Init();               // allocates the PSRAM buffers
void Lock();
void Unlock();

// All of these need the lock held.
const Band& CurrentBand();
void ResetLocked();
void FoldSegmentLocked(const Band& b, unsigned k, unsigned centre, const uint8_t* codes);
void FinishSweepLocked(const Band& b);
int BestQuietChannel(const Band& b, int* out_pct);
unsigned NearestChannel(const Band& b, float mhz);
float ColToMhz(const Band& b, int x);
int MhzToCol(const Band& b, float mhz);
inline float DbOf(uint8_t code) { return (static_cast<float>(code) - kFloorCode) / 2.0f; }

// A synthetic 2.4/5 GHz scene for the demo, one capture in natural FFT order.
void DemoSegment(unsigned centre, uint8_t* codes);

uint64_t NowMs();

}  // namespace spec
