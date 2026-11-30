// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// The spectrum model: bands, the trace, peak hold, waterfall history, density, the channel
// scorecard and a coarse overview of every band. Ported from esp32c5-spectrum-cardputer
// (main.c). Unlike the CardputerZero app it keeps every FFT bin (80 MHz / 1024 = 78 kHz), so
// the screen can zoom and pan without measuring again. Levels are dB above the noise floor,
// never dBm: ESP-SDR's gain is not calibrated.
#pragma once

#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace spec {

constexpr int kFftN = 1024;        // FFT points per capture (ESP-SDR MAX_FFT)
constexpr float kBinMhz = 80.0f / kFftN;  // 78.125 kHz: the finest detail there is
constexpr int kSegMhz = 32;        // each capture is used over its central 32 MHz
constexpr int kDcMaskBins = 6;     // bins either side of DC replaced by their neighbours' mean
constexpr int kRangeDb = 48;       // trace scale: noise floor to +48 dB
constexpr int kPadDb = 4;          // and 4 dB below the floor
constexpr int kGreenDb = 36;       // colour ramp is fully green at +36 dB
constexpr int kFloorCode = 80;     // the noise floor sits at power code 80 (codes are 2 x dB)
constexpr int kBusyDb = 6;         // a bin is "busy" at +6 dB or more
constexpr int kLev = kRangeDb + kPadDb;
constexpr int kMaxSegs = 8;
constexpr int kMaxCh = 48;

constexpr int kMaxBins = 3072;     // the widest band (240 MHz) in bins
constexpr int kWfRows = 1200;      // waterfall history: a row every 500 ms, 10 minutes
constexpr int kWfRowMs = 500;
constexpr int kOvPerMhz = 1;       // overview: one value per MHz

struct Band {
  const char* name;        // "2.4 GHz"
  const char* short_name;  // "5G 36-64"
  unsigned start, end;     // MHz
  unsigned ch_first, ch_last, ch_step;
  unsigned ch_base_mhz;    // channel centre = base + 5 * ch
};

constexpr int kBandCount = 4;
extern const Band kBands[kBandCount];
inline int BandBins(const Band& b) { return static_cast<int>((b.end - b.start) / kBinMhz + 0.5f); }
inline int BandSegs(const Band& b) { return static_cast<int>((b.end - b.start + kSegMhz - 1) / kSegMhz); }
inline unsigned SegCentre(const Band& b, int k) { return b.start + kSegMhz / 2 + k * kSegMhz; }
inline float BinToMhz(const Band& b, float bin) { return b.start + bin * kBinMhz; }
inline float MhzToBin(const Band& b, float mhz) { return (mhz - b.start) / kBinMhz; }

enum class Link : uint8_t { kSearching = 0, kConnecting = 1, kConnected = 2, kDemo = 3 };

struct Overview {
  uint8_t level[256];      // per MHz, power code relative to the floor (0 = never measured)
  uint64_t updated_ms = 0; // when any part last changed
  uint32_t version = 0;
};

// Shared between the radio task and the UI task. Hold Lock() to touch it.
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
  char status[128] = "";     // what the link is doing, for the waiting screen
  uint32_t link_version = 0;

  // measurements, per bin of the current band
  bool has_data = false;
  uint8_t* col = nullptr;    // this sweep
  uint8_t* shown = nullptr;  // short average of col: what the trace draws
  uint8_t* peak = nullptr;
  float* avg_lin = nullptr;
  float* row_sum = nullptr;
  float seg_floor[kMaxSegs];
  int row_n = 0;
  uint64_t row_t0_ms = 0;
  uint8_t* wf = nullptr;     // [kWfRows][kMaxBins] heat 0..255, ring; row wf_head is newest
  int wf_head = 0;
  int wf_rows = 0;
  uint32_t wf_version = 0;
  uint32_t* dens = nullptr;  // [kMaxBins][kLev]
  uint32_t sweeps = 0;
  int8_t ch_busy[kMaxCh];
  uint32_t ch_hot[kMaxCh];
  uint32_t ch_total[kMaxCh];
  uint32_t data_version = 0; // bumped on every finished sweep

  Overview ov[kBandCount];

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
// A capture of another band, for the overview only.
void FoldOverviewLocked(int band, unsigned centre, const uint8_t* codes);
int BestQuietChannel(const Band& b, const int8_t* busy, int* out_pct);
unsigned NearestChannel(const Band& b, float mhz);
inline float DbOf(uint8_t code) { return (static_cast<float>(code) - kFloorCode) / 2.0f; }

// A synthetic 2.4/5 GHz scene for the demo, one capture in natural FFT order.
void DemoSegment(unsigned centre, uint8_t* codes);

uint64_t NowMs();

}  // namespace spec
